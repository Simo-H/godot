// Optional WDDM scheduling sampler for the Windows Vulkan timing capture.
// Separate file and thread keep KMT queries out of the render/queue hot path.
#if defined(WINDOWS_ENABLED) && defined(_MSC_VER) && __has_include(<d3dkmthk.h>)
#include "rendering_device_driver_vulkan.h"

#include "core/io/file_access.h"
#include "core/os/os.h"

#include <windows.h>
#include <winternl.h>
#include <d3dkmthk.h>

void RenderingDeviceDriverVulkan::_sample_windows_gpu(void *p_data) {
	Thread::set_name("WDDM sampler");
	Timeline &capture = *static_cast<Timeline *>(p_data);
	auto query = reinterpret_cast<decltype(&D3DKMTQueryStatistics)>(GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "D3DKMTQueryStatistics"));
	ERR_FAIL_NULL(query);
	D3DKMT_QUERYSTATISTICS adapter = {};
	adapter.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
	memcpy(&adapter.AdapterLuid, &capture.adapter_luid, sizeof(LUID));
	ERR_FAIL_COND(query(&adapter) < 0);
	const uint32_t nodes = adapter.QueryResult.AdapterInformation.NodeCount;
	ERR_FAIL_COND(nodes == 0 || nodes > 256);
	Ref<FileAccess> file = FileAccess::open("user://windows-gpu.bin", FileAccess::WRITE);
	ERR_FAIL_COND(file.is_null());

	// Raw cumulative statistics. Do not infer packet timestamps from sampling.
	struct Sample {
		uint64_t begin, end, node, process_ticks, adapter_ticks, switches, queued, completed, dma, retired, preempted, faulted;
	};
	LocalVector<Sample> samples;
	samples.reserve(2048);
	bool any = false;
	while (!capture.stop_sampling.is_set()) {
		for (uint32_t i = 0; i < nodes; i++) {
			Sample sample = {};
			sample.node = i;
			D3DKMT_QUERYSTATISTICS process = {};
			process.Type = D3DKMT_QUERYSTATISTICS_PROCESS_NODE;
			process.AdapterLuid = adapter.AdapterLuid;
			process.hProcess = GetCurrentProcess();
			process.QueryProcessNode.NodeId = i;
			sample.begin = OS::get_singleton()->get_ticks_usec();
			if (query(&process) < 0) {
				continue;
			}
			D3DKMT_QUERYSTATISTICS global = {};
			global.Type = D3DKMT_QUERYSTATISTICS_NODE;
			global.AdapterLuid = adapter.AdapterLuid;
			global.QueryNode.NodeId = i;
			if (query(&global) < 0) {
				continue;
			}
			sample.end = OS::get_singleton()->get_ticks_usec();
			const auto &stats = process.QueryResult.ProcessNodeInformation;
			sample.process_ticks = stats.RunningTime.QuadPart;
			sample.adapter_ticks = global.QueryResult.NodeInformation.GlobalInformation.RunningTime.QuadPart;
			sample.switches = stats.ContextSwitch;
			for (const auto &q : stats.PacketStatistics.QueuePacket) {
				sample.queued += q.PacketSubmited;
				sample.completed += q.PacketCompleted;
			}
			for (const auto &d : stats.PacketStatistics.DmaPacket) {
				sample.dma += d.PacketSubmited;
				sample.retired += d.PacketCompleted;
				sample.preempted += d.PacketPreempted;
				sample.faulted += d.PacketFaulted;
			}
			samples.push_back(sample);
			any = true;
		}
		if (samples.size() >= 1024) {
			file->store_buffer(reinterpret_cast<const uint8_t *>(samples.ptr()), samples.size() * sizeof(Sample));
			samples.clear();
		}
		OS::get_singleton()->delay_usec(8000);
	}
	if (!samples.is_empty()) {
		file->store_buffer(reinterpret_cast<const uint8_t *>(samples.ptr()), samples.size() * sizeof(Sample));
	}
	if (!any) {
		WARN_PRINT("WDDM node statistics unavailable for this Vulkan device.");
	}
}
#endif
