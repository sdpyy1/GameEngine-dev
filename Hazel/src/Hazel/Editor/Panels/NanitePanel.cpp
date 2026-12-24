#include "hzpch.h"
#include "NanitePanel.h"

#include <cstdio>
#include <imgui.h>

namespace GameEngine {

	NanitePanel::NanitePanel()
	{
		Refresh();
	}

	void NanitePanel::Refresh()
	{
		m_Models = AssetManager::ScanModelSerialization();
		m_Status = "Scanned " + std::to_string(m_Models.size()) + " model source files.";
	}

	std::string NanitePanel::DisplayPath(const std::filesystem::path& path) const
	{
		std::error_code ec;
		const std::filesystem::path relative = std::filesystem::relative(path, std::filesystem::path(APP_WORKING_DIR), ec);
		return !ec ? relative.string() : path.string();
	}

	void NanitePanel::OnImGuiRender()
	{
		if (!isOpen)
			return;

		ImGui::Begin("Nanite Debug", &isOpen);
		if (ImGui::Button("Refresh"))
			Refresh();
		ImGui::SameLine();
		ImGui::TextDisabled("Build triangle edge adjacency and connected components");

		if (!m_Status.empty())
			ImGui::TextDisabled("%s", m_Status.c_str());
		if (m_HasLastReport)
			DrawLastBuildReport();

		if (ImGui::BeginTable("NaniteModelTable", 4,
			ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp))
		{
			ImGui::TableSetupColumn("Source Model", ImGuiTableColumnFlags_WidthStretch, 0.36f);
			ImGui::TableSetupColumn("Serialized Asset", ImGuiTableColumnFlags_WidthStretch, 0.34f);
			ImGui::TableSetupColumn("Nanite Data", ImGuiTableColumnFlags_WidthFixed, 110.0f);
			ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, 110.0f);
			ImGui::TableHeadersRow();

			for (const ModelSerializationInfo& model : m_Models)
			{
				if (!model.IsSerialized())
					continue;

				const bool hasNanite = AssetManager::HasNaniteData(model.serializedPath);
				ImGui::PushID(model.sourcePath.string().c_str());
				ImGui::TableNextRow();

				ImGui::TableSetColumnIndex(0);
				ImGui::TextWrapped("%s", DisplayPath(model.sourcePath).c_str());

				ImGui::TableSetColumnIndex(1);
				ImGui::TextWrapped("%s", DisplayPath(model.serializedPath).c_str());

				ImGui::TableSetColumnIndex(2);
				if (hasNanite)
					ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.45f, 1.0f), "Built");
				else
					ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f), "Missing");

				ImGui::TableSetColumnIndex(3);
				if (ImGui::Button(hasNanite ? "Rebuild" : "Build Nanite"))
				{
					const std::filesystem::path sourcePath = model.sourcePath;
					m_LastReport = {};
					const bool success = AssetManager::BuildNaniteForSerializedModel(
						model.serializedPath, &m_LastReport);
					m_HasLastReport = true;
					m_Status = success ? "Built Nanite topology: " + DisplayPath(sourcePath)
					                   : "Topology build failed: " + DisplayPath(sourcePath);
				}
				ImGui::PopID();
			}

			ImGui::EndTable();
		}

		ImGui::End();
	}

	void NanitePanel::DrawLastBuildReport()
	{
		if (!ImGui::CollapsingHeader("Last Build Report", ImGuiTreeNodeFlags_DefaultOpen))
			return;

		ImGui::Text("Status: %s", m_LastReport.bSuccess ? "Success" : "Not implemented / Failed");
		if (!m_LastReport.Error.empty())
			ImGui::TextWrapped("%s", m_LastReport.Error.c_str());

		ImGui::Text("Input: %u vertices | %u triangles",
			m_LastReport.InputVertexCount, m_LastReport.InputTriangleCount);
		ImGui::Text("Connected components: %u", m_LastReport.ConnectedComponentCount);
	}

}
