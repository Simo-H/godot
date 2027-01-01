#pragma once

#include <cstdint>

// Set and sampled on the recording thread. Only copy the snapshot into
// the presentation job, never retain a pointer to the recording thread.
struct RecordTiming {
	uint64_t start = 0;
	uint64_t graph = 0;
	uint64_t close = 0;
	uint64_t end = 0;
};
inline thread_local RecordTiming current_record_timing;

// The frame owner publishes these samples to the driver in begin_segment.
// Command pool resets on transfer threads must not enter the frame timeline.
struct RecycleTiming {
	uint64_t start = 0;
	uint64_t recycled = 0;
	uint64_t command_end = 0;
	uint64_t report_end = 0;
	uint64_t descriptor_end = 0;
	uint64_t command_cycles = 0;
	uint64_t descriptor_cycles = 0;
};
inline thread_local RecycleTiming current_recycle_timing;
