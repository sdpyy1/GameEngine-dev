#pragma once

#include "Hazel/Renderer/RDG/Buffer/RDGScatterUploadBuffer.h"
#include "Hazel/Utils/SpanAllocator.h"
#include <memory>
#include <unordered_map>
#include <vector>

namespace GameEngine { class RDGComputePassBuilder; }

namespace GameEngine::Nanite
{
	class NaniteRuntime;

	class FStreamingManager
	{
	public:
		bool Add(const std::shared_ptr<NaniteRuntime>& Resources);
		void BeginAsyncUpdate(RDGBuilder& GraphBuilder);

		// Call after BeginAsyncUpdate. Matches common/nanite.glsl, bindings 0 and 1.
		bool HasResources() const { return Hierarchy.DataBuffer.buffer != nullptr; }
		void BindForRead(RDGBuilder& GraphBuilder, RDGComputePassBuilder& Pass, uint32_t Set = 1);

	private:
		struct FHeapBuffer
		{
			FSpanAllocator Allocator;
			FRDGScatterUploadBuffer UploadBuffer;
			RDGBufferPool::PooledBuffer DataBuffer{};
			std::vector<uint32_t> PendingWords;

			void Upload(RDGBuilder& GraphBuilder, const char* Name, uint32_t CapacityBytes);
		};

		struct FRegistration
		{
			uint32_t HierarchyOffset;
			uint32_t RootPageIndex;
			uint32_t RuntimeResourceID;
		};

		// ArchiveID identifies a build even when the same file is loaded via two paths.
		std::unordered_map<uint64_t, FRegistration> Registrations;
		uint32_t NumPages = 0;
		// In fully resident mode this region spans the whole pool, in DWORDs.
		FHeapBuffer ClusterPageData; // Allocator offsets are relative to the root page region.
		FHeapBuffer Hierarchy; // Offsets and upload counts are in DWORDs.
	};
}
