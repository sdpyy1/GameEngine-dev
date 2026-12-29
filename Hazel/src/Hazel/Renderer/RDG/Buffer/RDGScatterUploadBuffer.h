#pragma once

#include <cstdint>
#include <map>
#include "Hazel/Renderer/RDG/RDGPool.h"

namespace GameEngine
{
	class RDGBuilder;
	class RDGBufferHandle;

	// 一批离散写入。所有索引和数量都以元素为单位，元素大小必须是 4 字节的倍数。
	class FRDGScatterUploadBuffer
	{
	public:
		FRDGScatterUploadBuffer() = default;
		FRDGScatterUploadBuffer(const FRDGScatterUploadBuffer&) = delete;
		FRDGScatterUploadBuffer& operator=(const FRDGScatterUploadBuffer&) = delete;

		void Init(uint32_t maxScatters, uint32_t bytesPerElement = sizeof(uint32_t));
		void Reset();
		void Add(uint32_t index, const void* data, uint32_t count = 1);
		// 直接填充映射内存。指针只在当前批次提交前有效，同一批的目标区间不能重叠。
		void* Add_GetRef(uint32_t index, uint32_t count = 1);
		uint32_t GetNumScatters() const { return m_NumScatters; }

		// 在当前帧的 RDG 中插入 Compute Pass，提交后可以立即开始下一批。
		void ResourceUploadTo(RDGBuilder& builder, RDGBufferHandle destination);

	private:
		uint32_t m_MaxScatters = 0;
		uint32_t m_NumScatters = 0;
		uint32_t m_BytesPerElement = sizeof(uint32_t);
		std::map<uint32_t, uint32_t> m_Ranges; // [begin, end)
		RDGBufferPool::PooledBuffer m_ScatterBuffer{};
		RDGBufferPool::PooledBuffer m_UploadBuffer{};
	};
}
