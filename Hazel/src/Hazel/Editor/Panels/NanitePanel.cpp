#include "hzpch.h"
#include "NanitePanel.h"

#include <algorithm>
#include <imgui.h>

namespace GameEngine {

	NanitePanel::NanitePanel()
	{
		Refresh();
	}

	void NanitePanel::Refresh()
	{
		m_Models = AssetManager::ScanModelSerialization();
		m_Models.erase(std::remove_if(m_Models.begin(), m_Models.end(), [](const ModelSerializationInfo& model)
		{
			return !model.IsSerialized();
		}), m_Models.end());
		m_Status = "Serialized models: " + std::to_string(m_Models.size());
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

		if (!m_Status.empty())
			ImGui::TextDisabled("%s", m_Status.c_str());

		if (ImGui::BeginTable("NaniteModelTable", 3,
			ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp))
		{
			ImGui::TableSetupColumn("Source Model", ImGuiTableColumnFlags_WidthStretch, 0.36f);
			ImGui::TableSetupColumn("Serialized Asset", ImGuiTableColumnFlags_WidthStretch, 0.34f);
			ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, 110.0f);
			ImGui::TableHeadersRow();

			for (const ModelSerializationInfo& model : m_Models)
			{
				ImGui::PushID(model.sourcePath.string().c_str());
				ImGui::TableNextRow();

				ImGui::TableSetColumnIndex(0);
				ImGui::TextWrapped("%s", DisplayPath(model.sourcePath).c_str());

				ImGui::TableSetColumnIndex(1);
				ImGui::TextWrapped("%s", DisplayPath(model.serializedPath).c_str());

				ImGui::TableSetColumnIndex(2);
				if (ImGui::Button("Partition"))
				{
					const bool success = AssetManager::BuildNaniteForSerializedModel(model.serializedPath);
					const std::string sourcePath = DisplayPath(model.sourcePath);
					m_Status = success ? "Nanite partition complete: " + sourcePath
					                   : "Nanite partition failed: " + sourcePath;
				}
				ImGui::PopID();
			}

			ImGui::EndTable();
		}

		ImGui::End();
	}

}
