#ifndef VIDEO_H
#define VIDEO_H

class Video;

#include "../chip_desc.h"
#include "../video_desc.h"
#include "../settings.h"
#include <functional>

class Video
{
protected:
    uint64_t scanline_time;
    uint64_t current_time;
    uint64_t initial_time;

    uint32_t v_size;
    uint32_t v_pos;

    std::vector<float> color;

    // For RGB monitors. The colors change too often to draw each change with OpenGL, and the three signals
    // don't change at exactly the same time. So the brightness of each pixel is added up in software.
    struct RgbBeam {
        struct Color { float r, g, b, unused; };

        int width = 0;                  // Pixels per line, same as in the output
        std::vector<Color> line;        // Current line
        std::vector<uint32_t> pixels;   // Finished lines
        uint32_t texture = 0;

        float scale = 0;                // Pixels per time unit, for the line length and width below
        uint64_t scale_time = 0;
        int scale_width = 0;
    } beam;

    void adjust_screen_params();
    void draw(Chip* chip);
    void draw_rgb(Chip* chip);
    void finish_rgb_line();
    void finish_rgb_frame();
    void draw_overlays();
    void init_color_lut(const double (*r)[3]);
    void clear();
    void swap_buffers();

    int x{}, y{};
    int width{}, height{};
    int window_width{}, window_height{}; // including the space beside the picture

    uint32_t mso[2]{}, rbo[2]{};
    uint32_t fbo[2]{}, tex[2]{};
    int double_buffer{};

public:
    const VideoDesc* desc;
    uint32_t frame_count;
    uint64_t last_frame_time{}; // emulated time when the last frame was completed
    uint64_t frame_period{}; // emulated time between the last two frames
    std::function<void()> on_frame; // called after each completed frame
    enum VideoPins { HBLANK_PIN = 9, VBLANK_PIN = 10 };

    Video();
    ~Video() { }
    void video_init(int width, int height, const Settings::Video& settings, bool keep_picture = false);
    void reset(); // before a new circuit, its time starts at 0 again
    uint32_t get_output() { return tex[1 - double_buffer]; }
    void activate();
    void deactivate();
    static CUSTOM_LOGIC( video );

    static Video* createDefault(phoenix::VerticalLayout& layout, phoenix::Viewport*& viewport);
};

extern CHIP_DESC( VIDEO );

#endif
