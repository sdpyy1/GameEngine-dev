#pragma once

#include "EditorPanel.h"
#include "Hazel/Asset/AssetManager.h"

namespace GameEngine {
	class NanitePanel : public EditorPanel
	{
	public:
		NanitePanel();
		void OnImGuiRender() override;

	private:
		void Refresh();
		std::string DisplayPath(const std::filesystem::path& path) const;

	private:
		std::vector<ModelSerializationInfo> m_Models;
		std::string m_Status;
	};
}
