/**************************************************************************/
/*  idle_frame_pacer.h                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#pragma once

#include "core/templates/safe_refcount.h"

// Main-thread predictor. The render thread only publishes the timestamp of
// its last completed draw. This is CPU completion, not GPU presentation.
class IdleFramePacer {
	static inline SafeNumeric<uint64_t> last_draw_end;
	uint64_t submitted = 0;
	uint64_t draw_us = 0;
	uint64_t process_us = 0;
	int warmup = 0;

public:
	static void draw_finished(uint64_t p_end) { last_draw_end.set(p_end); }

	static uint64_t get_last_draw_end() { return last_draw_end.get(); }

	void reset() {
		submitted = 0;
		warmup = 0;
	}

	uint32_t delay(uint64_t p_now) const {
		if (warmup < 4 || !submitted || last_draw_end.get() >= submitted || p_now < submitted) {
			return 0;
		}
		// Leave 500 us for scheduler jitter. Skip sub-millisecond sleeps on
		// platforms with coarse timers. Never spin or wait on a fence here.
		const uint64_t elapsed = p_now - submitted;
		const uint64_t needed = elapsed + process_us + 500;
		if (draw_us < needed + 1000) {
			return 0;
		}
		return MIN(uint64_t(4000), draw_us - needed);
	}

	void observe(uint64_t p_process_us, uint64_t p_submit) {
		const uint64_t end = last_draw_end.get();
		if (submitted && end > submitted && end <= p_submit && p_submit - submitted < 50000 && p_process_us < 30000) {
			const uint64_t duration = end - submitted;
			draw_us = warmup ? (7 * draw_us + duration) / 8 : duration;
			process_us = warmup ? (7 * process_us + p_process_us) / 8 : p_process_us;
			warmup = MIN(4, warmup + 1);
		} else {
			warmup = 0;
		}
		submitted = p_submit;
	}
};
