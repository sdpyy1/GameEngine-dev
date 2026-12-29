#include "hzpch.h"
#include "AssetManager.h"
#include "Hazel/Core/Application.h"
#include "Hazel/Renderer/RenderSystem/RenderManager.h"
#include "Hazel/Renderer/RenderResource/RenderResourceManager.h"
#include <system_error>
namespace GameEngine {

namespace {

std::filesystem::path GetNaniteAssetPath(const std::filesystem::path& ModelPath, uint32_t SubmeshIndex)
{
	auto Path = ModelPath.parent_path() / ModelPath.stem();
	Path += "_submesh" + std::to_string(SubmeshIndex) + ".hNanite";
	return Path;
}

bool LoadNaniteRuntime(SubmeshData& Submesh, const std::filesystem::path& Path)
{
	auto Runtime = std::make_shared<Nanite::NaniteRuntime>();
	if (!Runtime->Load(Path))
		return false;

	if (!APP_RENDERSYSTEM->GetNaniteStreamingManager().Add(Runtime))
		return false;
	Submesh.naniteRuntime = std::move(Runtime);
	return true;
}

	// Historical note for the removed per-LOD preview cache:
	// Bump this when the DAG extraction or simplification changes. Old preview meshes
	// can otherwise hide fixes because they share the same source timestamp.

void RebuildSubmeshGPUResources(SubmeshData& Submesh, const std::vector<uint32_t>& TriangleClusters = {})
{
	Submesh.blas.reset();
	Submesh.vertexBuffer = std::make_shared<VertexBuffer>();
	Submesh.vertexBuffer->SetPosition(Submesh.mesh->position);
	Submesh.vertexBuffer->SetNormal(Submesh.mesh->normal);
	Submesh.vertexBuffer->SetTangent(Submesh.mesh->tangent);
	Submesh.vertexBuffer->SetTexCoord(Submesh.mesh->texCoord);
	Submesh.vertexBuffer->SetColor(Submesh.mesh->color);
	Submesh.vertexBuffer->SetBoneIndex(Submesh.mesh->boneIndex);
	Submesh.vertexBuffer->SetBoneWeight(Submesh.mesh->boneWeight);
	Submesh.vertexBuffer->SetBoundingBox(Submesh.mesh->box);
	Submesh.indexBuffer = std::make_shared<IndexBuffer>();
	Submesh.indexBuffer->SetIndex(Submesh.mesh->index, TriangleClusters);

	if (RENDER_ENABLE_RAY_TRACING)
	{
		RHIBottomLevelAccelerationStructureInfo BLASInfo = {};
		BLASInfo.vertexBuffer = Submesh.vertexBuffer->positionBuffer;
		BLASInfo.indexBuffer = Submesh.indexBuffer->buffer;
		BLASInfo.triangleCount = Submesh.mesh->TriangleNum();
		BLASInfo.vertexStride = sizeof(glm::vec3);
		Submesh.blas = APP_DYNAMICRHI->CreateBottomLevelAccelerationStructure(BLASInfo);
	}
}

}

	std::unordered_map<UUID, std::shared_ptr<Asset>> AssetManager::AssetsMapByUUID;
	std::unordered_map<std::filesystem::path, std::shared_ptr<Asset>> AssetManager::AssetsMapByPath;

	void AssetManager::LoadNaniteResources(Model& model, const std::filesystem::path& serializedPath)
	{
		std::error_code Error;
		const auto ModelTime = std::filesystem::last_write_time(serializedPath, Error);
		if (Error)
			return;

		auto& Submeshes = model.GetSubmeshes();
		for (uint32_t Index = 0; Index < Submeshes.size(); ++Index)
		{
			const auto Path = GetNaniteAssetPath(serializedPath, Index);
			const auto BuildTime = std::filesystem::last_write_time(Path, Error);
			if (Error || BuildTime < ModelTime)
				continue;

			LoadNaniteRuntime(Submeshes[Index], Path);
		}
	}

	bool AssetManager::BuildNaniteForSerializedModel(const std::filesystem::path& serializedPath)
	{
		try {
			if (!std::filesystem::exists(serializedPath)) {
				LOG_ERROR("Cannot partition Nanite model [{}]: serialized file not found.", serializedPath.string());
				return false;
			}

			ModelRef model = DeserializeAsset<Model>(serializedPath);
			if (!model || !model->IsValid()) {
				LOG_ERROR("Cannot partition Nanite model [{}]: no submeshes loaded.", serializedPath.string());
				return false;
			}

			bool hasTriangles = false;
			for (uint32_t SubmeshIndex = 0; SubmeshIndex < model->GetSubmeshes().size(); ++SubmeshIndex) {
				SubmeshData& submesh = model->GetSubmeshes()[SubmeshIndex];
				const auto& Source = submesh.nanitePreviewSourceMesh ? submesh.nanitePreviewSourceMesh : submesh.mesh;
				if (!Source || Source->TriangleNum() == 0)
					continue;

				hasTriangles = true;
				const auto PagePath = GetNaniteAssetPath(serializedPath, SubmeshIndex);
				if (!Nanite::NaniteBuilder::BuildNanite(*Source, PagePath))
					return false;
				if (!LoadNaniteRuntime(submesh, PagePath))
					return false;
			}
			return hasTriangles;
		}
		catch (const std::exception& exception) {
			LOG_ERROR("Cannot partition Nanite model [{}]: {}", serializedPath.string(), exception.what());
			return false;
		}
	}

	bool AssetManager::ApplyNaniteLODForSerializedModel(const std::filesystem::path& serializedPath, uint32_t LODLevel)
	{
		try {
			if (LODLevel > 32)
			{
				LOG_WARN("Nanite LOD {} is outside the preview range [0, 32].", LODLevel);
				return false;
			}

			ModelRef model = DeserializeAsset<Model>(serializedPath);
			if (!model || !model->IsValid())
				return false;

			auto& Submeshes = model->GetSubmeshes();
			std::vector<Nanite::FLODPreview> Previews(Submeshes.size());
			for (uint32_t SubmeshIndex = 0; SubmeshIndex < Submeshes.size(); ++SubmeshIndex)
			{
				auto& submesh = Submeshes[SubmeshIndex];
				if (!submesh.mesh || submesh.mesh->index.empty())
					continue;
				const auto& Runtime = submesh.naniteRuntime;
				if (!Runtime || Runtime->HierarchyRootIndices.empty())
				{
					LOG_WARN("[Nanite] Missing or outdated data for [{}] submesh {}. Run Nanite Debug > Build Nanite.",
						serializedPath.string(), SubmeshIndex);
					return false;
				}

				const auto& Source = submesh.nanitePreviewSourceMesh ? submesh.nanitePreviewSourceMesh : submesh.mesh;
				const uint32_t SourceTriangleCount = Source->TriangleNum();
				auto& Preview = Previews[SubmeshIndex];
					// Submeshes can reach their terminal groups at different levels.
				const uint32_t LastLOD = static_cast<uint32_t>(Runtime->HierarchyRootIndices.size() - 1);
				const uint32_t Selected = std::min(LODLevel, LastLOD);
				Preview = Runtime->BuildMeshForLOD(Selected);
				const auto& LODMesh = Preview.Geometry;
				if (!LODMesh)
				{
					LOG_WARN("[Nanite] Cannot preview LOD {} of [{}]. Run Nanite Debug > Build Nanite.",
						Selected, Runtime->AssetPath.string());
					return false;
				}

				uint32_t InvalidIndexCount = 0;
				uint32_t DegenerateTriangleCount = 0;
				for (size_t Index = 0; Index + 2 < LODMesh->index.size(); Index += 3)
				{
					const uint32_t A = LODMesh->index[Index];
					const uint32_t B = LODMesh->index[Index + 1];
					const uint32_t C = LODMesh->index[Index + 2];
					if (A >= LODMesh->position.size() || B >= LODMesh->position.size() || C >= LODMesh->position.size())
					{
						++InvalidIndexCount;
						continue;
					}
					const auto Cross = glm::cross(LODMesh->position[B] - LODMesh->position[A],
						LODMesh->position[C] - LODMesh->position[A]);
					if (A == B || B == C || C == A || glm::dot(Cross, Cross) < 1.0e-12f)
						++DegenerateTriangleCount;
				}
				LOG_INFO("[Nanite] LOD {} submesh {}: source {} triangles -> {} vertices, {} triangles, {} degenerate, {} invalid indices.",
					Selected, SubmeshIndex, SourceTriangleCount, LODMesh->position.size(), LODMesh->TriangleNum(),
					DegenerateTriangleCount, InvalidIndexCount);
				if (InvalidIndexCount != 0)
					return false;
			}
			for (size_t Index = 0; Index < Submeshes.size(); ++Index)
			{
				if (!Previews[Index].Geometry)
					continue;
				auto& Submesh = Submeshes[Index];
				if (!Submesh.nanitePreviewSourceMesh)
					Submesh.nanitePreviewSourceMesh = Submesh.mesh;
				Submesh.mesh = std::move(Previews[Index].Geometry);
				RebuildSubmeshGPUResources(Submesh, Previews[Index].TriangleClusters);
			}

			LOG_INFO("[Nanite] Applied fixed LOD {} to [{}].", LODLevel, serializedPath.string());
			return true;
		}
		catch (const std::exception& exception) {
			LOG_WARN("Failed to apply Nanite LOD {} to [{}]: {}", LODLevel, serializedPath.string(), exception.what());
			return false;
		}
	}

	bool AssetManager::SetNanitePreviewForSerializedModel(const std::filesystem::path& serializedPath,
		bool bEnabled, uint32_t LODLevel)
	{
		if (bEnabled)
			return ApplyNaniteLODForSerializedModel(serializedPath, LODLevel);

		try {
			ModelRef model = DeserializeAsset<Model>(serializedPath);
			if (!model || !model->IsValid())
				return false;

			for (SubmeshData& submesh : model->GetSubmeshes())
			{
				if (submesh.nanitePreviewSourceMesh)
				{
					submesh.mesh = std::move(submesh.nanitePreviewSourceMesh);
					RebuildSubmeshGPUResources(submesh);
				}
			}
			return true;
		}
		catch (const std::exception& exception) {
			LOG_ERROR("Failed to toggle Nanite preview for [{}]: {}", serializedPath.string(), exception.what());
			return false;
		}
	}

	ModelMemoryStats AssetManager::InspectModel(const std::filesystem::path& sourcePath)
	{
		ModelMemoryStats stats;
		stats.inspected = true;
		std::error_code ec;
		stats.sourceBytes = std::filesystem::file_size(sourcePath, ec);

		ModelSpec spec;
		spec.loadMaterials = false;
		spec.uploadGPU = false;
		spec.genBLAS = false;
		spec.buildDistanceField = false;

		try {
			Model model(sourcePath.string(), spec);
			if (!model.IsValid()) {
				stats.error = "Assimp did not produce any submeshes. The format or required decoder may be unsupported.";
				return stats;
			}
			stats.modelObjectBytes = sizeof(Model);
			for (const SubmeshData& submeshData : model.GetSubmeshes()) {
				if (!submeshData.mesh)
					continue;

				const Mesh& mesh = *submeshData.mesh;
				MeshMemoryStats meshStats;
				meshStats.name = mesh.name;
				meshStats.vertexCount = mesh.position.size();
				meshStats.indexCount = mesh.index.size();
				meshStats.triangleCount = mesh.index.size() / 3;
				meshStats.positionBytes = mesh.position.capacity() * sizeof(glm::vec3);
				meshStats.normalBytes = mesh.normal.capacity() * sizeof(glm::vec3);
				meshStats.tangentBytes = mesh.tangent.capacity() * sizeof(glm::vec4);
				meshStats.texCoordBytes = mesh.texCoord.capacity() * sizeof(glm::vec2);
				meshStats.colorBytes = mesh.color.capacity() * sizeof(glm::vec3);
				meshStats.boneIndexBytes = mesh.boneIndex.capacity() * sizeof(glm::ivec4);
				meshStats.boneWeightBytes = mesh.boneWeight.capacity() * sizeof(glm::vec4);
				meshStats.indexBytes = mesh.index.capacity() * sizeof(uint32_t);
				meshStats.boneBytes = mesh.bone.capacity() * sizeof(BoneInfo);
				for (const BoneInfo& bone : mesh.bone)
					meshStats.boneBytes += bone.name.capacity() * sizeof(char);
				meshStats.objectBytes = sizeof(Mesh);

				stats.vertexCount += meshStats.vertexCount;
				stats.indexCount += meshStats.indexCount;
				stats.triangleCount += meshStats.triangleCount;
				stats.totalBytes += meshStats.TotalBytes();
				stats.submeshes.push_back(std::move(meshStats));
			}
			stats.totalBytes += stats.modelObjectBytes;
			stats.valid = true;
		}
		catch (const std::exception& exception) {
			stats.error = exception.what();
		}
		return stats;
	}



	// 只是为了序列化时先加载原始模型数据，不需要CPU信息
	ModelRef AssetManager::LoadModel(std::string path, const ModelSpec& modelSpec) {
		return std::make_shared<Model>(path, modelSpec);
	}

}
