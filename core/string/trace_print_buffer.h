#pragma once

// Profiling only. Print handlers still run at the original call site.
void begin_trace_print_buffer();
void flush_trace_print_buffer();
