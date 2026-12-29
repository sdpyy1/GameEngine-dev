#include "hzpch.h"
#include "RDGScatterUploadBuffer.h"
#include "Hazel/Renderer/RDG/RDGBuilder.h"
#include "Hazel/Renderer/RenderResource/Shader.h"
#include <cstring>
#include <numeric>
#include <stdexcept>

namespace GameEngine
{
	namespace
	{
		struct ScatterParameters
		{
			uint32_t wordCount;
			uint32_t wordsPerElement;
		};

		struct ScatterPipeline
		{
			RHIRootSignatureRef root;
			RHIComputePipelineRef pipeline;

			ScatterPipeline()
			{
				auto shader = Shader("rdg/scatterUpload", SHADER_FREQUENCY_COMPUTE).GetRHIShader();
				RHIRootSignatureInfo info;
				info.AddEntryFromReflect(shader).AddPushConstant({ sizeof(ScatterParameters), SHADER_FREQUENCY_COMPUTE });
				root = RHI_DYNAMICRHI->CreateRootSignature(info);
				pipeline = RHI_DYNAMICRHI->CreateComputePipeline({ shader, root });
			}
		};

		RDGBufferPool::PooledBuffer AllocateUpload(uint32_t size)
		{
			RHIBufferInfo info = {};
			info.size = size;
			info.memoryUsage = MEMORY_USAGE_CPU_TO_GPU;
			info.type = RESOURCE_TYPE_BUFFER;
			info.creationFlag = BUFFER_CREATION_PERSISTENT_MAP;
			auto pooled = RDGBufferPool::Get()->Allocate(info);
			if (!pooled.buffer || !pooled.buffer->Map())
				throw std::runtime_error("Cannot map RDG scatter upload buffer");
			return pooled;
		}
	}

	void FRDGScatterUploadBuffer::Init(uint32_t maxScatters, uint32_t bytesPerElement)
	{
		if (!bytesPerElement || bytesPerElement % sizeof(uint32_t))
			throw std::invalid_argument("Scatter element size must be a positive multiple of 4");
		if (maxScatters > UINT32_MAX / bytesPerElement)
			throw std::overflow_error("Scatter upload exceeds the RDG buffer size limit");
		if (m_NumScatters)
			throw std::logic_error("Submit the pending scatter batch before calling Init");

		m_MaxScatters = maxScatters;
		m_BytesPerElement = bytesPerElement;
	}

	void FRDGScatterUploadBuffer::Reset()
	{
		m_ScatterBuffer = {};
		m_UploadBuffer = {};
		m_Ranges.clear();
		m_NumScatters = 0;
		m_MaxScatters = 0;
		m_BytesPerElement = sizeof(uint32_t);
	}

	void* FRDGScatterUploadBuffer::Add_GetRef(uint32_t index, uint32_t count)
	{
		if (!count)
			return nullptr;
		if (count > m_MaxScatters - m_NumScatters || index > UINT32_MAX / m_BytesPerElement - count)
			throw std::out_of_range("Scatter upload capacity or destination offset exceeded");

		const uint32_t end = index + count;
		auto next = m_Ranges.lower_bound(index);
		if ((next != m_Ranges.end() && next->first < end) ||
			(next != m_Ranges.begin() && std::prev(next)->second > index))
			throw std::invalid_argument("Overlapping scatter writes in one dispatch");

		if (!m_NumScatters)
		{
			m_ScatterBuffer = AllocateUpload(m_MaxScatters * sizeof(uint32_t));
			m_UploadBuffer = AllocateUpload(m_MaxScatters * m_BytesPerElement);
		}
		m_Ranges.emplace_hint(next, index, end);
		auto indices = static_cast<uint32_t*>(m_ScatterBuffer.buffer->Map()) + m_NumScatters;
		std::iota(indices, indices + count, index);
		auto data = static_cast<uint8_t*>(m_UploadBuffer.buffer->Map()) + m_NumScatters * m_BytesPerElement;
		m_NumScatters += count;
		return data;
	}

	void FRDGScatterUploadBuffer::Add(uint32_t index, const void* data, uint32_t count)
	{
		if (!count)
			return;
		if (!data)
			throw std::invalid_argument("Missing scatter upload data");
		void* target = Add_GetRef(index, count);
		std::memcpy(target, data, count * m_BytesPerElement);
	}

	void FRDGScatterUploadBuffer::ResourceUploadTo(RDGBuilder& builder, RDGBufferHandle destination)
	{
		if (!m_NumScatters)
			return;

		auto graph = builder.GetGraph();
		auto dst = destination.ID() < graph->NodeCount() ? graph->GetNode<RDGBufferNode>(destination.ID()) : nullptr;
		if (!dst || !(dst->GetInfo().type & RESOURCE_TYPE_RW_BUFFER))
			throw std::invalid_argument("Scatter destination must be a writable RDG buffer");
		if (m_Ranges.rbegin()->second > dst->GetInfo().size / m_BytesPerElement)
			throw std::out_of_range("Scatter write exceeds destination buffer");

		static const ScatterPipeline shader;
		const uint32_t indexBytes = m_NumScatters * sizeof(uint32_t);
		const uint32_t dataBytes = m_NumScatters * m_BytesPerElement;
		m_ScatterBuffer.buffer->FlushMappedRange(0, indexBytes);
		m_UploadBuffer.buffer->FlushMappedRange(0, dataBytes);

		const std::string name = "ScatterUpload_" + dst->Name() + "_" + std::to_string(graph->NodeCount());
		auto indices = builder.CreateBuffer(name + "_Indices").Import(std::move(m_ScatterBuffer.buffer), m_ScatterBuffer.state).Finish();
		auto data = builder.CreateBuffer(name + "_Data").Import(std::move(m_UploadBuffer.buffer), m_UploadBuffer.state).Finish();
		const uint32_t words = dataBytes / 4;
		const uint32_t stride = m_BytesPerElement / 4;
		builder.CreateComputePass(name)
			.RootSignature(shader.root)
			.ReadStorage(0, 0, 0, indices, 0, indexBytes)
			.ReadStorage(0, 1, 0, data, 0, dataBytes)
			.ReadWrite(0, 2, 0, destination)
			.Execute([words, stride](RDGPassContext context) {
				ScatterParameters params{ words, stride };
				auto command = context.command;
				command->SetComputePipeline(shader.pipeline);
				command->BindDescriptorSet(context.descriptors[0], 0);
				command->PushConstants(&params, sizeof(params), SHADER_FREQUENCY_COMPUTE);
				// Vulkan 保证每个维度至少支持 65535 个工作组。
				const uint32_t groups = (words + 63) / 64;
				const uint32_t y = (groups + 65534u) / 65535u;
				command->Dispatch((groups + y - 1) / y, y, 1);
			}).Finish();

		m_Ranges.clear();
		m_NumScatters = 0;
	}
}
