#pragma once

#include "EditorPanel.h"
#include "Hazel/Asset/AssetManager.h"
#include "Hazel/Asset/Nanite/NaniteTypes.h"

namespace GameEngine {
	class NanitePanel : public EditorPanel
	{
	public:
		NanitePanel();
		void OnImGuiRender() override;

	private:
		void Refresh();
		void DrawLastBuildReport();
		std::string DisplayPath(const std::filesystem::path& path) const;

	private:
		std::vector<ModelSerializationInfo> m_Models;
		Nanite::NaniteBuildReport m_LastReport;
		bool m_HasLastReport = false;
		std::string m_Status;
	};
}
