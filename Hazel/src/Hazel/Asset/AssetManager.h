#pragma once
#include "Asset.h"
#include "Model.h"
#include "Hazel/Core/Definations.h"
#include "Hazel/Asset/Nanite/NaniteBuilder.h"
#include <optional>
#include <functional>
#include <filesystem>
/*
     资产管理器功能：
	 1. 资产序列化和反序列化
	 2. 资产缓存和加载
	 3. 原始资源加载
*/
namespace GameEngine {
	struct MeshMemoryStats
	{
		std::string name;
		uint64_t vertexCount = 0;
		uint64_t indexCount = 0;
		uint64_t triangleCount = 0;
		uint64_t positionBytes = 0;
		uint64_t normalBytes = 0;
		uint64_t tangentBytes = 0;
		uint64_t texCoordBytes = 0;
		uint64_t colorBytes = 0;
		uint64_t boneIndexBytes = 0;
		uint64_t boneWeightBytes = 0;
		uint64_t indexBytes = 0;
		uint64_t boneBytes = 0;
		uint64_t objectBytes = 0;

		uint64_t GeometryBytes() const {
			return positionBytes + normalBytes + tangentBytes + texCoordBytes + colorBytes +
				boneIndexBytes + boneWeightBytes + indexBytes + boneBytes;
		}
		uint64_t TotalBytes() const { return objectBytes + GeometryBytes(); }
	};

	struct ModelMemoryStats
	{
		bool inspected = false;
		bool valid = false;
		std::string error;
		uint64_t sourceBytes = 0;
		uint64_t modelObjectBytes = 0;
		uint64_t totalBytes = 0;
		uint64_t vertexCount = 0;
		uint64_t indexCount = 0;
		uint64_t triangleCount = 0;
		std::vector<MeshMemoryStats> submeshes;
	};

	struct SubmeshSerializationStats
	{
		std::string name;
		uint64_t vertexCount = 0;
		uint64_t indexCount = 0;
		uint64_t triangleCount = 0;
		uint64_t geometryBytes = 0;
		double distanceFieldBuildTimeMs = 0.0;
		uint64_t distanceFieldSampleCount = 0;
		uint64_t distanceFieldDataBytes = 0;
		uint64_t distanceFieldStorageBytes = 0;
		uint32_t distanceFieldResolutionX = 0;
		uint32_t distanceFieldResolutionY = 0;
		uint32_t distanceFieldResolutionZ = 0;
		bool distanceFieldBuildAttempted = false;
		bool distanceFieldValid = false;
	};

	struct ModelSerializationReport
	{
		uint64_t sourceBytes = 0;
		uint64_t serializedBytes = 0;
		uint64_t vertexCount = 0;
		uint64_t indexCount = 0;
		uint64_t triangleCount = 0;
		uint64_t geometryBytes = 0;
		double distanceFieldBuildTimeMs = 0.0;
		uint64_t distanceFieldSampleCount = 0;
		uint64_t distanceFieldDataBytes = 0;
		uint64_t distanceFieldStorageBytes = 0;
		std::vector<SubmeshSerializationStats> submeshes;
	};

	struct ModelSerializationInfo
	{
		std::filesystem::path sourcePath;
		std::filesystem::path serializedPath;
		bool serialized = false;

		bool IsSerialized() const { return serialized; }
	};

	class AssetManager {
	public:
		static std::filesystem::path GetModelSerializedPath(const std::filesystem::path& sourcePath) {
			const uint64_t stableUID = std::hash<std::string>()(std::filesystem::absolute(sourcePath).string());
			return std::filesystem::path(APP_SERIALIZE_MODEL_PATH) /
				(sourcePath.stem().string() + "_" + UUID(stableUID).ToString() + APP_SERIALIZE_MODEL_EXT);
		}

		// Nanite 数据单独存为 .hModel.hNanite 伴生文件，避免改动旧 .hModel 的二进制布局。
		static std::filesystem::path GetNaniteDataPath(const std::filesystem::path& serializedPath) {
			return std::filesystem::path(serializedPath.string() + ".hNanite");
		}

		static bool HasNaniteData(const std::filesystem::path& serializedPath) {
			return std::filesystem::exists(GetNaniteDataPath(serializedPath));
		}

		static bool LoadNaniteData(const std::filesystem::path& serializedPath, Nanite::NaniteAssetData& output) {
			const std::filesystem::path nanitePath = GetNaniteDataPath(serializedPath);
			std::ifstream is(nanitePath, std::ios::binary);
			if (!is.is_open()) {
				LOG_ERROR("Failed to open Nanite data [{}].", nanitePath.string());
				return false;
			}
			try {
				cereal::BinaryInputArchive archive(is);
				archive(output);
			}
			catch (const std::exception& exception) {
				LOG_ERROR("Failed to deserialize Nanite data [{}]: {}", nanitePath.string(), exception.what());
				return false;
			}
			return true;
		}

		static bool SaveNaniteData(const std::filesystem::path& serializedPath, const Nanite::NaniteAssetData& data) {
			const std::filesystem::path nanitePath = GetNaniteDataPath(serializedPath);
			std::filesystem::create_directories(nanitePath.parent_path());
			std::ofstream os(nanitePath, std::ios::binary);
			if (!os.is_open()) {
				LOG_ERROR("Failed to open Nanite data for writing [{}].", nanitePath.string());
				return false;
			}
			try {
				cereal::BinaryOutputArchive archive(os);
				archive(data);
			}
			catch (const std::exception& exception) {
				LOG_ERROR("Failed to serialize Nanite data [{}]: {}", nanitePath.string(), exception.what());
				return false;
			}
			LOG_INFO("Serialized Nanite data to {}", nanitePath.string());
			return true;
		}

		// Build the current Nanite mesh topology stage for each serialized submesh.
		static bool BuildNaniteForSerializedModel(const std::filesystem::path& serializedPath,
			Nanite::NaniteBuildReport* report = nullptr) {
			if (!std::filesystem::exists(serializedPath)) {
				LOG_ERROR("Cannot build Nanite: serialized model [{}] does not exist.", serializedPath.string());
				return false;
			}

			ModelRef model = DeserializeAsset<Model>(serializedPath);
			if (!model || !model->IsValid()) {
				LOG_ERROR("Cannot build Nanite: failed to deserialize [{}].", serializedPath.string());
				return false;
			}

			Nanite::NaniteAssetData assetData;
			assetData.Submeshes.resize(model->GetSubmeshes().size());

			Nanite::NaniteBuildReport summary = {};
			bool allSubmeshesBuilt = true;
			for (size_t i = 0; i < model->GetSubmeshes().size(); ++i) {
				const SubmeshData& submesh = model->GetSubmeshes()[i];
				if (!submesh.mesh)
					continue;

				Nanite::NaniteBuildReport subReport = {};
				allSubmeshesBuilt &= Nanite::NaniteBuilder::BuildNanite(*submesh.mesh, assetData.Submeshes[i], &subReport);
				summary.InputVertexCount += subReport.InputVertexCount;
				summary.InputTriangleCount += subReport.InputTriangleCount;
				summary.ConnectedComponentCount += subReport.ConnectedComponentCount;
				if (!subReport.Error.empty())
					summary.Error = subReport.Error;
			}
			summary.bSuccess = allSubmeshesBuilt && !assetData.Submeshes.empty();
			assetData.Report = summary;

			if (report)
				*report = summary;

			if (summary.bSuccess)
				SaveNaniteData(serializedPath, assetData);
			return summary.bSuccess;
		}

		static bool IsModelSource(const std::filesystem::path& path) {
			const std::string extension = path.extension().string();
			return extension == ".fbx" || extension == ".obj" || extension == ".gltf" || extension == ".glb";
		}

		static std::vector<ModelSerializationInfo> ScanModelSerialization() {
			std::vector<ModelSerializationInfo> result;
			const std::filesystem::path modelRoot(APP_MODEL_PATH);
			if (!std::filesystem::exists(modelRoot))
				return result;

			std::error_code ec;
			for (const auto& entry : std::filesystem::recursive_directory_iterator(modelRoot, ec)) {
				if (ec) {
					ec.clear();
					continue;
				}
				if (!entry.is_regular_file(ec) || !IsModelSource(entry.path()))
					continue;

				ModelSerializationInfo info;
				info.sourcePath = entry.path();
				info.serializedPath = GetModelSerializedPath(entry.path());
				info.serialized = !info.serializedPath.empty() && std::filesystem::exists(info.serializedPath, ec);
				result.push_back(std::move(info));
			}

			std::sort(result.begin(), result.end(), [](const auto& lhs, const auto& rhs) {
				if (lhs.IsSerialized() != rhs.IsSerialized())
					return lhs.IsSerialized();
				return lhs.sourcePath.string() < rhs.sourcePath.string();
			});
			return result;
		}

		// Imports only CPU geometry for inspection. It deliberately skips materials,
		// GPU buffers and SDF baking so refreshing the manager stays cheap and safe.
		static ModelMemoryStats InspectModel(const std::filesystem::path& sourcePath);

		static bool SerializeModel(const std::filesystem::path& sourcePath,
			const ModelSpec& modelSpec = ModelSpec{},
			ModelSerializationReport* report = nullptr) {
			if (!IsModelSource(sourcePath) || !std::filesystem::exists(sourcePath)) {
				LOG_ERROR("Cannot serialize model source [{}].", sourcePath.string());
				return false;
			}
			try {
				return SerializeAsset<Model>(sourcePath, modelSpec, report);
			}
			catch (const std::exception& exception) {
				LOG_ERROR("Failed to serialize model [{}]: {}", sourcePath.string(), exception.what());
				return false;
			}
		}

		static bool DeleteSerializedModel(const std::filesystem::path& sourcePath) {
			const std::filesystem::path serializedPath = GetModelSerializedPath(sourcePath);
			std::error_code ec;
			const bool removed = std::filesystem::remove(serializedPath, ec);
			if (ec) {
				LOG_ERROR("Failed to delete serialized model [{}]: {}", serializedPath.string(), ec.message());
				return false;
			}

			const uint64_t stableUID = std::hash<std::string>()(std::filesystem::absolute(sourcePath).string());
			AssetsMapByPath.erase(serializedPath.string());
			AssetsMapByUUID.erase(UUID(stableUID));
			if (removed)
				LOG_INFO("Deleted serialized model [{}].", serializedPath.string());
			return removed;
		}

		// 给定原始资源路径，序列化资产到 APP_SERIALIZE_PATH
		template<typename T>
		static bool SerializeAsset(std::filesystem::path path,
			const ModelSpec& modelSpec = ModelSpec{},
			ModelSerializationReport* report = nullptr) {
			if constexpr (std::is_same_v<T, Model>) {
				ModelRef loadedModel = LoadModel(path.string(), modelSpec);
				if (!loadedModel || !loadedModel->IsValid()) {
					LOG_ERROR("Cannot serialize model [{}] because Assimp produced no submeshes.", path.string());
					return false;
				}

				if (report)
				{
					*report = {};
					std::error_code reportError;
					report->sourceBytes = std::filesystem::file_size(path, reportError);
					report->submeshes.reserve(loadedModel->GetSubmeshes().size());
					for (const SubmeshData& submeshData : loadedModel->GetSubmeshes())
					{
						if (!submeshData.mesh)
							continue;

						const Mesh& mesh = *submeshData.mesh;
						SubmeshSerializationStats submeshStats;
						submeshStats.name = mesh.name;
						submeshStats.vertexCount = mesh.position.size();
						submeshStats.indexCount = mesh.index.size();
						submeshStats.triangleCount = mesh.index.size() / 3;
						submeshStats.geometryBytes =
							mesh.position.size() * sizeof(glm::vec3) +
							mesh.normal.size() * sizeof(glm::vec3) +
							mesh.tangent.size() * sizeof(glm::vec4) +
							mesh.texCoord.size() * sizeof(glm::vec2) +
							mesh.color.size() * sizeof(glm::vec3) +
							mesh.boneIndex.size() * sizeof(glm::ivec4) +
							mesh.boneWeight.size() * sizeof(glm::vec4) +
							mesh.index.size() * sizeof(uint32_t) +
							mesh.bone.size() * sizeof(BoneInfo);
						submeshStats.distanceFieldBuildAttempted = mesh.WasDistanceFieldBuildAttempted();
						submeshStats.distanceFieldBuildTimeMs = mesh.GetDistanceFieldBuildTimeMs();
						submeshStats.distanceFieldValid = mesh.HasDistanceField();
						if (const MeshDistanceFieldData* distanceField = mesh.GetDistanceField(); distanceField && distanceField->IsValid())
						{
							submeshStats.distanceFieldSampleCount = distanceField->SampleCount();
							submeshStats.distanceFieldDataBytes = distanceField->SampleDataBytes();
							submeshStats.distanceFieldStorageBytes = distanceField->StorageBytes();
							submeshStats.distanceFieldResolutionX = distanceField->resolution.x;
							submeshStats.distanceFieldResolutionY = distanceField->resolution.y;
							submeshStats.distanceFieldResolutionZ = distanceField->resolution.z;
						}

						report->vertexCount += submeshStats.vertexCount;
						report->indexCount += submeshStats.indexCount;
						report->triangleCount += submeshStats.triangleCount;
						report->geometryBytes += submeshStats.geometryBytes;
						report->distanceFieldBuildTimeMs += submeshStats.distanceFieldBuildTimeMs;
						report->distanceFieldSampleCount += submeshStats.distanceFieldSampleCount;
						report->distanceFieldDataBytes += submeshStats.distanceFieldDataBytes;
						report->distanceFieldStorageBytes += submeshStats.distanceFieldStorageBytes;
						report->submeshes.push_back(std::move(submeshStats));
					}
				}

			// 用源文件路径派生稳定 UUID：同一源模型每次序列化的 UUID 一致，
			// 文件名固定 -> 重复序列化直接覆盖旧文件，而不是生成新的随机 UUID 文件，
			// 同时保证场景中对模型 UUID 的引用不会因重新序列化而失效。
			uint64_t stableUID = std::hash<std::string>()(std::filesystem::absolute(path).string());
			loadedModel->SetUUID(UUID(stableUID));

			// 序列化前删除同一源模型之前的序列化文件（按文件名前缀匹配），
			// 避免历史遗留的随机 UUID 文件越积越多。
			if (std::filesystem::exists(APP_SERIALIZE_MODEL_PATH)) {
				const std::string stem = path.stem().string();
				std::error_code ec;
				for (const auto& entry : std::filesystem::directory_iterator(APP_SERIALIZE_MODEL_PATH)) {
					if (!entry.is_regular_file()) continue;
					const auto& ep = entry.path();
					if (ep.extension() != ".hModel") continue;
					std::string name = ep.stem().string();
					size_t pos = name.rfind('_');
					if (pos != std::string::npos && name.substr(0, pos) == stem) {
						std::filesystem::remove(ep, ec);
					}
				}
			}
				std::filesystem::path savePath(APP_SERIALIZE_MODEL_PATH + path.stem().string() + "_" + loadedModel->GetUUID().ToString() + APP_SERIALIZE_MODEL_EXT);
				DoSerialize<Model>(loadedModel, savePath);
				const bool serialized = std::filesystem::exists(savePath);
				if (serialized && report)
				{
					std::error_code reportError;
					report->serializedBytes = std::filesystem::file_size(savePath, reportError);
				}
				return serialized;
			}
			return false;
		}

		// 给定已序列化的模型文件，从中记录的源路径重新序列化并覆盖。
		// 适用于源模型被修改（如切线/法线修复）后，不用重新定位源文件即可一键重导。
		static void ReserializeAsset(std::filesystem::path serializedModelPath) {
			if (serializedModelPath.extension().string() != APP_SERIALIZE_MODEL_EXT) {
				LOG_ERROR("ReserializeAsset: [{}] is not a serialized model.", serializedModelPath.string());
				return;
			}
			// 反序列化已序列化模型，读取其内部记录的源文件路径（Model 序列化时保存的是原始资源路径）
			ModelRef loadedModel = DeserializeAsset<Model>(serializedModelPath);
			if (!loadedModel) {
				LOG_ERROR("ReserializeAsset: failed to deserialize [{}].", serializedModelPath.string());
				return;
			}
			std::string sourcePath = loadedModel->GetPath();
			// 仅为了读取源路径而反序列化，立即从缓存移除并释放其 GPU 资源，避免泄漏
			AssetsMapByPath.erase(serializedModelPath.string());
			AssetsMapByUUID.erase(loadedModel->GetUUID());
			loadedModel = nullptr;

			if (sourcePath.empty() || !std::filesystem::exists(sourcePath)) {
				LOG_ERROR("ReserializeAsset: source path [{}] not found, cannot reserialize [{}].", sourcePath, serializedModelPath.string());
				return;
			}
			LOG_INFO("ReserializeAsset: reserializing [{}] from source [{}]", serializedModelPath.string(), sourcePath);
			SerializeAsset<Model>(sourcePath);
		}

		// 反序列化资产
		template<typename T>
		static std::shared_ptr<T> DeserializeAsset(std::filesystem::path filePath) {
			if constexpr (std::is_same_v<T, Model>){
				if (AssetsMapByPath.find(filePath) != AssetsMapByPath.end()) {
					return  std::static_pointer_cast<T>(AssetsMapByPath[filePath]);
				}
				ModelRef loadedModel = std::make_shared<Model>();
				DoDeserialize<Model>(loadedModel, filePath);
				AssetsMapByPath[filePath.string()] = loadedModel;
				AssetsMapByUUID[loadedModel->GetUUID()] = loadedModel;
				return loadedModel;
			}
			else {
                LOG_ERROR("Asset not found and No Serialize file Find!");
                return nullptr;
			}
			 
		}

		// 获取资产，不存在时会寻找对应序列化文件并加载
		template<typename T>
		static std::shared_ptr<T> GetAsset(UUID handle) {
			std::shared_ptr<Asset> asset;
			if (AssetsMapByUUID.find(handle) == AssetsMapByUUID.end()) {
				if constexpr (std::is_same_v<T, Model>) {
					std::filesystem::path filePath = FindModelByUUID(APP_SERIALIZE_MODEL_PATH, handle).value();
					LOG_INFO("Model Not Find, Start Serialize from {}!", filePath.string());
					return DeserializeAsset<T>(filePath);
				}
				else {
					LOG_ERROR("Asset not found and No Serialize file Find!");
				}
			}
			return std::static_pointer_cast<T>(AssetsMapByUUID[handle]);
		}

		static ModelRef LoadModel(std::string path, const ModelSpec& modelSpec = ModelSpec{});

		static std::optional<std::filesystem::path> FindModelByUUID(const std::filesystem::path& basePath, const UUID& uuid)
		{
			if (!std::filesystem::exists(basePath))
				return std::nullopt;
			const std::string uuidStr = uuid.ToString();
			for (const auto& entry : std::filesystem::directory_iterator(basePath))
			{
				if (!entry.is_regular_file())
					continue;
				const auto& path = entry.path();
				if (path.extension() != ".hModel")
					continue;
				const std::string filename = path.stem().string();
				size_t pos = filename.rfind('_');
				if (pos == std::string::npos)
					continue;

				std::string fileUUID = filename.substr(pos + 1);

				if (fileUUID == uuidStr)
					return path;
			}

			return std::nullopt;
		}
	
	private:
		template<typename T>
		static void DoDeserialize(std::shared_ptr<T>& assetRef, std::filesystem::path& path) {
			std::ifstream is(path, std::ios::binary);
			if (!is.is_open()) { LOG_ERROR("Failed to open file for scene deserialization"); }
			cereal::BinaryInputArchive archive(is);
			archive(assetRef);
		}

		template<typename T>
		static void DoSerialize(std::shared_ptr<T>& assetRef, std::filesystem::path& path) {
			std::filesystem::create_directories(path.parent_path());
			std::ofstream os(path, std::ios::binary);
			if (!os.is_open()) { LOG_ERROR("Failed to open file for scene serialization"); }
			cereal::BinaryOutputArchive archive(os);
			archive(assetRef);
			LOG_INFO("Serialize to {0}", path);
		}

	private:

		static std::unordered_map<UUID, std::shared_ptr<Asset>> AssetsMapByUUID;
		static std::unordered_map<std::filesystem::path, std::shared_ptr<Asset>> AssetsMapByPath;
	};
}
