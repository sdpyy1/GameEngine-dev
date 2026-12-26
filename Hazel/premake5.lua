project "Hazel"
	kind "ConsoleApp"
	language "C++"
	cppdialect "C++17"
	staticruntime "off"

	targetdir ("%{wks.location}/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/bin-int/" .. outputdir .. "/%{prj.name}")

	pchheader "hzpch.h"
	pchsource "src/hzpch.cpp"

	files
	{
		"src/**.h",
		"src/**.cpp",
		"vendor/stb_image/**.h",
		"vendor/stb_image/**.cpp",
		"vendor/glm/glm/**.hpp",
		"vendor/glm/glm/**.inl",
		"vendor/VMA/VulkanMemoryAllocator/**.h",
		"vendor/VMA/VulkanMemoryAllocator/**.cpp",
		"vendor/ImGuizmo/ImGuizmo.h",
		"vendor/ImGuizmo/ImGuizmo.cpp",
		"vendor/spirv_reflect/spirv_reflect.c",
		"vendor/meshoptimizer/src/**.h",
		"vendor/meshoptimizer/src/**.cpp",
		"%{IncludeDir.mikktspace}/mikktspace.c",
		"%{IncludeDir.VulkanSDK}/Include/Volk/volk.c",  -- 添加编译后会让原来架构找不到Vulkan接口找不到
		-- "%{IncludeDir.imgui_node_editor}/**.cpp"
		-- Shaders (not compiled by C++, only listed in IDE for editing)
		"Assets/Shader/**.glsl",
		"Assets/Shader/**.spv",
		"Assets/Shader/**.bat"
	}

	defines
	{
		"_CRT_SECURE_NO_WARNINGS",
		"GLFW_INCLUDE_NONE"
	}

	includedirs
	{
		"src",
		"vendor/spdlog/include",
		"%{IncludeDir.filewatch}",
		"%{IncludeDir.GLFW}",
		"%{IncludeDir.Glad}",
		"%{IncludeDir.ImGui}",
		"%{IncludeDir.glm}",
		"%{IncludeDir.stb_image}",
		"%{IncludeDir.entt}",
		"%{IncludeDir.mono}",
		"%{IncludeDir.yaml_cpp}",
		"%{IncludeDir.ImGuizmo}",
		"%{IncludeDir.VMA}",
		"%{IncludeDir.VulkanSDK}/Include",
		"%{IncludeDir.choc}",
		"%{IncludeDir.nfd}",
		"%{IncludeDir.assimp}",
		"%{IncludeDir.acl}",
		"%{IncludeDir.rtm}",
		"%{IncludeDir.spirv_reflect}",
		"vendor/meshoptimizer/src",
		"%{IncludeDir.cereal}",
		"%{IncludeDir.imgui_node_editor}",
		"%{IncludeDir.mikktspace}",
		"%{IncludeDir.Embree}",
		"vendor/metis/include"
	}

	libdirs
	{
		"%{LibraryDir.VulkanSDK}",
		"%{LibraryDir.assimp}",
		"%{LibraryDir.Embree}",
	}
	links
	{
		"GLFW",
		"Glad",
		"ImGui",
		"yaml-cpp",
		"opengl32.lib",
		"vulkan-1.lib",
		"%{Library.mono}",
		"NFD-Extended",
		"assimp-vc143-mtd.lib",
		"shadercd", 
        "shaderc_combinedd", 
        "glslangd", 
        "SPIRVd", 
        "spirv-toolsd" 
	}

	filter "files:vendor/ImGuizmo/**.cpp"
	flags { "NoPCH" }
	filter "files:vendor/spirv_reflect/spirv_reflect.c"
    flags { "NoPCH" }
	filter "files:vendor/meshoptimizer/src/**.cpp"
	flags { "NoPCH" }
	filter "files:**/volk.c"
    flags { "NoPCH" } 
	filter "files:**/mikktspace.c"
    flags { "NoPCH" } 

	filter "system:windows"
		systemversion "latest"

		defines
		{
		}

		links
		{
			"%{Library.WinSock}",
			"%{Library.WinMM}",
			"%{Library.WinVersion}",
			"%{Library.BCrypt}",
		}

	filter "configurations:Debug"
		defines { "HZ_DEBUG", "HZ_USE_EMBREE=1" }
		runtime "Debug"
		symbols "on"

		links
		{
			"embree4_d.lib",
			"vendor/metis/lib/Debug/metis.lib",
			"vendor/metis/lib/Debug/GKlib.lib",
			"%{Library.ShaderC_Debug}",
			"%{Library.SPIRV_Cross_Debug}",
			"%{Library.SPIRV_Cross_GLSL_Debug}"
		}

	filter "configurations:Release"
		defines { "HZ_RELEASE", "HZ_USE_EMBREE=1" }
		runtime "Release"
		optimize "on"

		links
		{
			"embree4.lib",
			"vendor/metis/lib/Release/metis.lib",
			"vendor/metis/lib/Release/GKlib.lib",
			"%{Library.ShaderC_Release}",
			"%{Library.SPIRV_Cross_Release}",
			"%{Library.SPIRV_Cross_GLSL_Release}"
		}

	filter "configurations:Dist"
		defines { "HZ_DIST", "HZ_USE_EMBREE=1" }
		runtime "Release"
		optimize "on"

		links
		{
			"embree4.lib",
			"vendor/metis/lib/Release/metis.lib",
			"vendor/metis/lib/Release/GKlib.lib",
			"%{Library.ShaderC_Release}",
			"%{Library.SPIRV_Cross_Release}",
			"%{Library.SPIRV_Cross_GLSL_Release}"
		}
	filter "configurations:Debug"
	postbuildcommands {
		'{COPY} "../Hazel/vendor/assimp/bin/windows/Debug/assimp-vc143-mtd.dll" "%{cfg.targetdir}"',
	'{COPY} "../Hazel/vendor/embree/bin/Debug/embree4_d.dll" "%{cfg.targetdir}"',
	'{COPY} "../Hazel/vendor/embree/bin/Debug/tbb12_debug.dll" "%{cfg.targetdir}"',
	}
	filter "configurations:Release"
	postbuildcommands {
	'{COPY} "../Hazel/vendor/embree/bin/Release/embree4.dll" "%{cfg.targetdir}"',
	'{COPY} "../Hazel/vendor/embree/bin/Release/tbb12.dll" "%{cfg.targetdir}"',
	}
	filter "configurations:Dist"
	postbuildcommands {
	'{COPY} "../Hazel/vendor/embree/bin/Release/embree4.dll" "%{cfg.targetdir}"',
	'{COPY} "../Hazel/vendor/embree/bin/Release/tbb12.dll" "%{cfg.targetdir}"',
	}
