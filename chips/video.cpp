#include "video.h"
#include "led_display.h"
#include "../circuit.h"
#include <phoenix.hpp>

#include "GL/glew.h"

#include <algorithm>
#include <xmmintrin.h>

using phoenix::VerticalLayout;
using phoenix::Viewport;

/*
	Inputs:
		1-8: VIDEO
		9: HBLANK
		10: VBLANK
	Outputs:
		None
*/

// for VideoMonitorType RGB
#define R_MASK (1 << 0)
#define G_MASK (1 << 1)
#define B_MASK (1 << 2)
#define HALF_MASK (1 << 3) // half intensity

#define HBLANK_MASK (1 << 8)
#define VBLANK_MASK (1 << 9)
#define VIDEO_MASK ((1 << 8) - 1)

// Use buffer to add capacitance to the video output, to smooth out high frequency noise.
// TODO: Is this accurate?
template <unsigned P>
CHIP_LOGIC(VIDEO_Buf) {
	pin[P + 10] = pin[P];
}

CHIP_DESC(VIDEO) =
{
	// TODO: Change delay values based on input resistance?
	CHIP_START(VIDEO_Buf<1>) INPUT_PINS(1) OUTPUT_PIN(11) OUTPUT_DELAY_NS(30.0, 30.0),
	CHIP_START(VIDEO_Buf<2>) INPUT_PINS(2) OUTPUT_PIN(12) OUTPUT_DELAY_NS(30.0, 30.0),
	CHIP_START(VIDEO_Buf<3>) INPUT_PINS(3) OUTPUT_PIN(13) OUTPUT_DELAY_NS(30.0, 30.0),
	CHIP_START(VIDEO_Buf<4>) INPUT_PINS(4) OUTPUT_PIN(14) OUTPUT_DELAY_NS(30.0, 30.0),
	CHIP_START(VIDEO_Buf<5>) INPUT_PINS(5) OUTPUT_PIN(15) OUTPUT_DELAY_NS(30.0, 30.0),
	CHIP_START(VIDEO_Buf<6>) INPUT_PINS(6) OUTPUT_PIN(16) OUTPUT_DELAY_NS(30.0, 30.0),
	CHIP_START(VIDEO_Buf<7>) INPUT_PINS(7) OUTPUT_PIN(17) OUTPUT_DELAY_NS(30.0, 30.0),
	CHIP_START(VIDEO_Buf<8>) INPUT_PINS(8) OUTPUT_PIN(18) OUTPUT_DELAY_NS(30.0, 30.0),
	CHIP_START(VIDEO_Buf<9>) INPUT_PINS(9) OUTPUT_PIN(19) OUTPUT_DELAY_NS(30.0, 30.0),
	CHIP_START(VIDEO_Buf<10>) INPUT_PINS(10) OUTPUT_PIN(20) OUTPUT_DELAY_US(1.0, 1.0),

	CUSTOM_CHIP_START(&Video::video)
		INPUT_PINS(11, 12, 13, 14, 15, 16, 17, 18, 19, 20),

	//CUSTOM_CHIP_START(&Video::video)
	//    INPUT_PINS(1, 2, 3, 4, 5, 6, 7, 8, 9, 10),

	CHIP_DESC_END
};

const VideoDesc VideoDesc::DEFAULT = VideoDesc();

Video::Video() : scanline_time(0), current_time(0), initial_time(0),
v_size(0), v_pos(0), frame_count(0), desc(&VideoDesc::DEFAULT), color(3 << 8) {
}

void Video::reset() {
	scanline_time = current_time = initial_time = 0;
	v_size = v_pos = 0;
	frame_count = 0;
	last_frame_time = frame_period = 0;
	std::fill(beam.line.begin(), beam.line.end(), RgbBeam::Color{});
	beam.pixels.clear();
}

void Video::video_init(int width, int height, const Settings::Video& settings, bool keep_picture) {
	// While the game is paused, there won't be a new picture
	const uint32_t old_fbo = fbo[1 - double_buffer], old_tex = tex[1 - double_buffer];
	const int old_x = this->x, old_y = this->y, old_width = this->width, old_height = this->height;
	keep_picture = keep_picture && old_fbo;

	for(int i = 0; i < 2; i++) {
		if(keep_picture && i == 1 - double_buffer) continue; // later
		glDeleteTextures(1, &tex[i]);
		glDeleteFramebuffers(1, &fbo[i]);
	}
	glDeleteRenderbuffers(2, rbo);
	glDeleteFramebuffers(2, mso);

	auto samples = [&] {
		switch(settings.multisampling) {
		default: [[fallthrough]];
		case Settings::Video::NONE:		return 1;
		case Settings::Video::TWO_X:	return 2;
		case Settings::Video::FOUR_X:	return 4;
		case Settings::Video::EIGHT_X:	return 8;
		}
	}();

	// generate FBO
	for(int i = 0; i < 2; i++) {
		// MSAA
		glGenFramebuffers(1, &mso[i]);
		glBindFramebuffer(GL_FRAMEBUFFER, mso[i]);
		glGenRenderbuffers(1, &rbo[i]);
		glBindRenderbuffer(GL_RENDERBUFFER, rbo[i]);
		glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, width, height);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rbo[i]);
		assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
		glViewport(0, 0, width, height);
		clear();
		glBindFramebuffer(GL_FRAMEBUFFER, 0);

		glGenFramebuffers(1, &fbo[i]);
		glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
		glGenTextures(1, &tex[i]);
		glBindTexture(GL_TEXTURE_2D, tex[i]);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); 
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
		assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
		glViewport(0, 0, width, height);
		clear();
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
	}

	window_width = width;
	window_height = height;

	// Keep aspect ratio
	unsigned x = 0;
	unsigned y = 0;

	bool horizontal = true;
	if(desc->orientation == ROTATE_90 || desc->orientation == ROTATE_270)
		horizontal = false;

	if(settings.keep_aspect && horizontal) {
		if(width > 4 * height / 3) {
			x = (width - 4 * height / 3) / 2;
			width = 4 * height / 3;
		} else if(height > 3 * width / 4) {
			y = (height - 3 * width / 4) / 2;
			height = 3 * width / 4;
		}
	} else if(settings.keep_aspect) // vertical
	{
		if(width > 3 * height / 4) {
			x = (width - 3 * height / 4) / 2;
			width = 3 * height / 4;
		} else if(height > 4 * width / 3) {
			y = (height - 4 * width / 3) / 2;
			height = 4 * width / 3;
		}
	}

	this->x = x;
	this->y = y;
	this->width = width;
	this->height = height;

	beam.width = horizontal ? width : height;
	beam.line.assign(beam.width, {});
	beam.pixels.clear();

	if(keep_picture) {
		glBindFramebuffer(GL_READ_FRAMEBUFFER, old_fbo);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo[1 - double_buffer]);
		glBlitFramebuffer(old_x, old_y, old_x + old_width, old_y + old_height, x, y, x + width, y + height, GL_COLOR_BUFFER_BIT, GL_LINEAR);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glDeleteTextures(1, &old_tex);
		glDeleteFramebuffers(1, &old_fbo);
	}
}

void Video::activate() {
	glEnable(GL_MULTISAMPLE);
	glBindFramebuffer(GL_FRAMEBUFFER, mso[double_buffer]);
	glViewport(x, y, width, height);
	adjust_screen_params();
}

void Video::deactivate() {
	glDisable(GL_MULTISAMPLE);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

void Video::clear() {
	glClearColor(0, 0, 0, 0);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void Video::swap_buffers() {
	glBindFramebuffer(GL_READ_FRAMEBUFFER, mso[double_buffer]);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo[double_buffer]);
	glBlitFramebuffer(0, 0, window_width, window_height, 0, 0, window_width, window_height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	double_buffer = 1 - double_buffer;
	glBindFramebuffer(GL_FRAMEBUFFER, mso[double_buffer]);
}

void Video::adjust_screen_params() {
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();

	switch(desc->orientation) {
	case ROTATE_90: glRotatef(90.0, 0.0, 0.0, -1.0); break;
	case ROTATE_180: glRotatef(180.0, 0.0, 0.0, -1.0); break;
	case ROTATE_270: glRotatef(270.0, 0.0, 0.0, -1.0); break;
	default: break;
	}
	glOrtho(0.0, scanline_time, v_size, 0.0, -1.0, 1.0);
	//printf("adjust_screen_params(): w = %lld, h = %d\n", scanline_time, v_size);

	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();

	if(desc->monitor_type == COLOR) {
		init_color_lut(desc->r_color);
	} else {
		VIDEO_RESISTOR_MATRIX temp;
		for(int i = 0; i < 8; i++)
			temp[i][0] = temp[i][1] = temp[i][2] = desc->r[i];

		init_color_lut(temp);
	}
}

void Video::init_color_lut(const double (*r)[3]) {
	// Initialize color array
	for(int i = 3; i < color.size(); i++) {
		int v = i / 3;
		int c = i % 3;

		double r_hi = 0.0, r_lo = 0.0;

		for(int j = 0; j < 8; j++) {
			if(r[j][c] < 1.0) continue; // Assume 1 Ohm minimum

			if(v & (1 << j))
				r_hi += 1.0 / r[j][c];
			else
				r_lo += 1.0 / r[j][c];
		}

		double val;
		if(r_lo < 1.0e-6) {
			val = 1.0;
		} else if(r_hi < 1.0e-6) {
			val = 0.0;
		} else {
			r_hi = 1.0 / r_hi;
			r_lo = 1.0 / r_lo;
			val = r_lo / (r_hi + r_lo);
		}

		color[i] = (val + desc->brightness) * desc->contrast; // TODO: user configurable brightness/contrast?

		//printf("Color %d: %g %g %g %g\n", i, r_lo, r_hi, val, color[i]);
	}
}

void Video::draw_rgb(Chip* chip) {
	const int rgb = chip->inputs & (R_MASK | G_MASK | B_MASK);
	if(!rgb || !scanline_time) return;

	// This is called for each color change, more than 100000 times per frame
	const float level = (chip->inputs & HALF_MASK) ? 0.5f : 1.f;
	const __m128 color = _mm_setr_ps((rgb & R_MASK) ? level : 0.f, (rgb & G_MASK) ? level : 0.f, (rgb & B_MASK) ? level : 0.f, 0.f);
	auto add = [&](int x, float coverage) {
		float* p = &beam.line[x].r;
		_mm_storeu_ps(p, _mm_add_ps(_mm_loadu_ps(p), _mm_mul_ps(color, _mm_set1_ps(coverage))));
	};

	if(beam.scale_time != scanline_time || beam.scale_width != beam.width) {
		beam.scale_time = scanline_time;
		beam.scale_width = beam.width;
		beam.scale = (float)beam.width / scanline_time;
	}
	// signed, because there is no fast conversion for unsigned
	const float start = std::min((float)int64_t(current_time - initial_time) * beam.scale, (float)beam.width);
	const float end = std::min((float)int64_t(chip->circuit->global_time - initial_time) * beam.scale, (float)beam.width);
	const int first = (int)start, last = (int)end;

	if(first == last) {
		if(first < beam.width) add(first, end - start);
		return;
	}

	add(first, first + 1 - start);
	for(int x = first + 1; x < last; x++)
		add(x, 1.f);
	if(last < beam.width) add(last, end - last);
}

void Video::finish_rgb_line() {
	const size_t offset = size_t(v_pos) * beam.width;
	if(beam.pixels.size() < offset + beam.width)
		beam.pixels.resize(offset + beam.width);

	auto to_byte = [](float f) { return uint32_t(std::min(f, 1.f) * 255.f + .5f); };
	for(int x = 0; x < beam.width; x++) {
		auto& p = beam.line[x];
		beam.pixels[offset + x] = to_byte(p.r) | to_byte(p.g) << 8 | to_byte(p.b) << 16 | 0xff000000;
		p = {};
	}
}

void Video::finish_rgb_frame() {
	if(!beam.width || !v_size) return;
	beam.pixels.resize(size_t(v_size) * beam.width);

	if(!beam.texture) glGenTextures(1, &beam.texture);
	glBindTexture(GL_TEXTURE_2D, beam.texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, beam.width, v_size, 0, GL_RGBA, GL_UNSIGNED_BYTE, beam.pixels.data());

	glEnable(GL_TEXTURE_2D);
	glBegin(GL_QUADS);
	glColor3f(1.f, 1.f, 1.f);
	glTexCoord2f(0.f, 0.f); glVertex3f(0.f, 0.f, 0.f);
	glTexCoord2f(1.f, 0.f); glVertex3f(scanline_time, 0.f, 0.f);
	glTexCoord2f(1.f, 1.f); glVertex3f(scanline_time, v_size, 0.f);
	glTexCoord2f(0.f, 1.f); glVertex3f(0.f, v_size, 0.f);
	glEnd();
	glDisable(GL_TEXTURE_2D);

	std::fill(beam.pixels.begin(), beam.pixels.end(), 0);
}

void Video::draw(Chip* chip) {
	if(desc->monitor_type == RGB) {
		draw_rgb(chip);
		return;
	}

	uint64_t start_time = current_time - initial_time;
	uint64_t end_time = chip->circuit->global_time - initial_time;

	if((chip->inputs & VIDEO_MASK) || desc->scan_mode == INTERLACED) // Falling edge
	{
		float* c = &color[(chip->inputs & VIDEO_MASK) * 3];

		glBegin(GL_QUADS);
		glColor3fv(c);

		glVertex3f(start_time, v_pos, 0.0);
		glVertex3f(end_time, v_pos, 0.0);
		glVertex3f(end_time, v_pos + 1.0, 0.0);
		glVertex3f(start_time, v_pos + 1.0, 0.0);
		glEnd();
	}
}

void Video::draw_overlays() {
	if(desc->overlays.empty()) return;

	glEnable(GL_BLEND);
	glBlendFunc(GL_ZERO, GL_SRC_COLOR);

	for(const VideoOverlay& o : desc->overlays) {
		double end_x = (o.width < 0.0) ? scanline_time : (o.x + o.width) / Circuit::timescale;
		double end_y = (o.height < 0.0) ? v_size : o.y + o.height;
		double start_x = o.x / Circuit::timescale;
		double start_y = o.y;

		glBegin(GL_QUADS);
		glColor3f(o.r, o.g, o.b);

		glVertex3f(start_x, start_y, 0.0);
		glVertex3f(end_x, start_y, 0.0);
		glVertex3f(end_x, end_y, 0.0);
		glVertex3f(start_x, end_y, 0.0);
		glEnd();
	}

	glDisable(GL_BLEND);
}

CUSTOM_LOGIC(Video::video) {
	Video* video = (Video*)chip->custom_data;
	uint64_t global_time = chip->circuit->global_time;

	// VBLANK rising edge, draw frame
	if(mask == VBLANK_MASK && !(chip->inputs & VBLANK_MASK)) {
		if(video->desc->scan_mode == INTERLACED)
			video->v_pos += ~video->v_pos & 1; // Round up to odd number

		if(video->v_pos != video->v_size) {
			video->v_size = video->v_pos;
			video->adjust_screen_params();
		}
		if(video->desc->monitor_type == RGB)
			video->finish_rgb_frame();
		video->draw_overlays();
		if(LedDisplay* display = chip->circuit->led_display) {
			glViewport(0, 0, video->window_width, video->window_height);
			display->draw(global_time, video->window_width, video->window_height, video->x, video->width);
			glViewport(video->x, video->y, video->width, video->height);
		}
		video->swap_buffers();
		if(video->desc->scan_mode == PROGRESSIVE)
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		video->frame_count++;
		video->frame_period = global_time - video->last_frame_time;
		video->last_frame_time = global_time;
		if(video->on_frame) video->on_frame();
	}
	// HBLANK rising edge, go to next line
	else if(mask == HBLANK_MASK && !(chip->inputs & HBLANK_MASK)) {
		// Skip length check on first/last line and during vblank, since some games
		// use a different horizontal count on the first or last scanline
		if(video->v_pos > 0 && video->v_pos < video->v_size && (global_time - video->initial_time) != video->scanline_time) {
			//printf("Adjust screen params old:%lld new:%lld pos:%d\n", video->scanline_time, global_time - video->initial_time, video->v_pos);
			video->scanline_time = global_time - video->initial_time;
			video->adjust_screen_params();
		}

		video->draw(chip);
		if(video->desc->monitor_type == RGB)
			video->finish_rgb_line();

		if(video->desc->scan_mode == INTERLACED)
			video->v_pos += 2;
		else
			video->v_pos++;
	}
	// VBLANK falling edge, set vblank start pos
	else if(mask == VBLANK_MASK && (chip->inputs & VBLANK_MASK)) {
		// Detect odd or even field. TODO: Is this accurate?
		if(video->desc->scan_mode == INTERLACED && (global_time - video->initial_time > video->scanline_time))
			video->v_pos = 1;
		else
			video->v_pos = 0;
	}
	// HBLANK falling edge, set initial time
	else if(mask == HBLANK_MASK && (chip->inputs & HBLANK_MASK)) {
		video->initial_time = global_time;
	}
	// Draw video
	else if(!(chip->inputs & (HBLANK_MASK | VBLANK_MASK))) {
		video->draw(chip);
	}

	chip->inputs ^= mask;
	video->current_time = global_time;
}
