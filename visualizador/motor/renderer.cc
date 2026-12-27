#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <pulse/pulseaudio.h>
#include <libprojectM/projectM.hpp>
#include <cstdio>
#include <jpeglib.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <unistd.h>

constexpr int Fps = 24;
constexpr int SampleRate = 48000;

struct Size { int width, height; };

static int option(const char *name, int fallback, int minimum, int maximum) {
    const char *value = std::getenv(name);
    return value ? std::clamp(std::atoi(value), minimum, maximum) : fallback;
}

class Graphics {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;

public:
    explicit Graphics(Size size) {
        auto get_platform_display = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
        if (!get_platform_display)
            throw std::runtime_error("EGL offscreen display is unavailable");
        display = get_platform_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        if (!eglInitialize(display, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_API))
            throw std::runtime_error("Could not initialize offscreen OpenGL");
        const EGLint options[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE
        };
        EGLConfig config;
        EGLint count = 0;
        if (!eglChooseConfig(display, options, &config, 1, &count) || !count)
            throw std::runtime_error("No offscreen OpenGL configuration");
        const EGLint dimensions[] = { EGL_WIDTH, size.width, EGL_HEIGHT, size.height, EGL_NONE };
        surface = eglCreatePbufferSurface(display, config, dimensions);
        const EGLint compatibility[] = {
            EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
            EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT,
            EGL_NONE
        };
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, compatibility);
        if (context == EGL_NO_CONTEXT || surface == EGL_NO_SURFACE
            || !eglMakeCurrent(display, surface, surface, context))
            throw std::runtime_error("Could not create projectM's OpenGL context");
    }

    ~Graphics() {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(display, context);
        eglDestroySurface(display, surface);
        eglTerminate(display);
    }
};

class Engine : public projectM {
public:
    using projectM::projectM;

    void announce(std::size_t index) const {
        std::cerr << "PROJECTM_PRESET\t"
                  << std::filesystem::path(getPresetURL(index)).filename().string() << '\n';
    }

    void presetSwitchedEvent(bool, std::size_t index) const override {
        announce(index);
    }
};

class Capture {
    pa_threaded_mainloop *loop = nullptr;
    pa_context *context = nullptr;
    pa_stream *stream = nullptr;
    bool started = false;
    bool ready = false;
    std::array<float, 4096> samples = {};
    std::size_t written = 0, delivered = 0;

    static void signal_context(pa_context *, void *data) {
        pa_threaded_mainloop_signal(static_cast<Capture *>(data)->loop, 0);
    }

    static void signal_stream(pa_stream *, void *data) {
        pa_threaded_mainloop_signal(static_cast<Capture *>(data)->loop, 0);
    }

    static void on_read(pa_stream *input, size_t, void *data) {
        auto *capture = static_cast<Capture *>(data);
        const void *buffer = nullptr;
        size_t bytes = 0;
        if (pa_stream_peek(input, &buffer, &bytes) < 0 || !bytes)
            return;
        const auto *pcm = static_cast<const float *>(buffer);
        for (size_t i = 0; i < bytes / sizeof(float); i++) {
            capture->samples[capture->written % capture->samples.size()] = pcm ? pcm[i] : 0;
            capture->written++;
        }
        pa_stream_drop(input);
    }

    bool connect(uint32_t input, const char *monitor) {
        context = pa_context_new(pa_threaded_mainloop_get_api(loop), "Nuclear projectM");
        if (!context)
            return false;
        pa_context_set_state_callback(context, signal_context, this);
        if (pa_context_connect(context, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0)
            return false;
        while (pa_context_get_state(context) != PA_CONTEXT_READY) {
            if (!PA_CONTEXT_IS_GOOD(pa_context_get_state(context)))
                return false;
            pa_threaded_mainloop_wait(loop);
        }
        const pa_sample_spec spec = { PA_SAMPLE_FLOAT32NE, SampleRate, 2 };
        pa_proplist *properties = pa_proplist_new();
        if (!properties)
            return false;
        // WirePlumber excludes explicitly marked monitors from Bluetooth call-mode switching.
        pa_proplist_sets(properties, "stream.monitor", "true");
        stream = pa_stream_new_with_proplist(context, "Visualización de Nuclear", &spec,
            nullptr, properties);
        pa_proplist_free(properties);
        if (!stream || pa_stream_set_monitor_stream(stream, input) < 0)
            return false;
        pa_stream_set_state_callback(stream, signal_stream, this);
        pa_stream_set_read_callback(stream, on_read, this);
        const pa_buffer_attr attributes = { UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, 4096 };
        if (pa_stream_connect_record(stream, monitor, &attributes, PA_STREAM_ADJUST_LATENCY) < 0)
            return false;
        while (pa_stream_get_state(stream) != PA_STREAM_READY) {
            if (!PA_STREAM_IS_GOOD(pa_stream_get_state(stream)))
                return false;
            pa_threaded_mainloop_wait(loop);
        }
        return true;
    }

public:
    Capture(uint32_t input, const char *monitor) {
        loop = pa_threaded_mainloop_new();
        if (!loop || pa_threaded_mainloop_start(loop) < 0)
            return;
        started = true;
        pa_threaded_mainloop_lock(loop);
        ready = connect(input, monitor);
        pa_threaded_mainloop_unlock(loop);
    }

    ~Capture() {
        if (started)
            pa_threaded_mainloop_stop(loop);
        if (stream) {
            pa_stream_disconnect(stream);
            pa_stream_unref(stream);
        }
        if (context) {
            pa_context_disconnect(context);
            pa_context_unref(context);
        }
        if (loop)
            pa_threaded_mainloop_free(loop);
    }

    void feed(PCM *pcm) {
        if (!ready)
            throw std::runtime_error("No se pudo capturar solo la salida de Nuclear");
        std::array<float, 4096> chunk;
        pa_threaded_mainloop_lock(loop);
        const bool active = pa_stream_get_state(stream) == PA_STREAM_READY;
        const auto count = std::min(written - delivered, samples.size());
        for (std::size_t i = 0; i < count; i++)
            chunk[i] = samples[(written - count + i) % samples.size()];
        delivered = written;
        pa_threaded_mainloop_unlock(loop);
        if (!active)
            throw std::runtime_error("La salida de Nuclear se desconectó");
        if (count)
            pcm->addPCMfloat_2ch(chunk.data(), static_cast<int>(count));
    }
};

static void encode(FILE *output, std::vector<unsigned char> &pixels, Size dimensions) {
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, dimensions.width, dimensions.height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    jpeg_compress_struct jpeg = {};
    jpeg_error_mgr errors;
    jpeg.err = jpeg_std_error(&errors);
    jpeg_create_compress(&jpeg);
    unsigned char *buffer = nullptr;
    unsigned long size = 0;
    jpeg_mem_dest(&jpeg, &buffer, &size);
    jpeg.image_width = dimensions.width;
    jpeg.image_height = dimensions.height;
    jpeg.input_components = 3;
    jpeg.in_color_space = JCS_RGB;
    jpeg_set_defaults(&jpeg);
    jpeg_set_quality(&jpeg, 75, TRUE);
    jpeg_start_compress(&jpeg, TRUE);
    while (jpeg.next_scanline < jpeg.image_height) {
        unsigned char *row = &pixels[(dimensions.height - 1 - jpeg.next_scanline) * dimensions.width * 3];
        jpeg_write_scanlines(&jpeg, &row, 1);
    }
    jpeg_finish_compress(&jpeg);
    const unsigned char length[] = {
        static_cast<unsigned char>(size >> 24), static_cast<unsigned char>(size >> 16),
        static_cast<unsigned char>(size >> 8), static_cast<unsigned char>(size)
    };
    fwrite(length, 1, sizeof length, output);
    fwrite(buffer, 1, size, output);
    fflush(output);
    free(buffer);
    jpeg_destroy_compress(&jpeg);
}

int main(int argc, char **argv) {
    try {
        bool test = argc == 2 && std::string(argv[1]) == "--test";
        if (!test && argc != 3)
            throw std::runtime_error("Uso: projectm-renderer <sink-input> <monitor>");
        // projectM's diagnostic output must stay out of the binary frame stream.
        auto close_file = [](FILE *file) { fclose(file); };
        std::unique_ptr<FILE, decltype(close_file)> output(fdopen(dup(fileno(stdout)), "wb"), close_file);
        if (!output || dup2(fileno(stderr), fileno(stdout)) < 0)
            throw std::runtime_error("Could not open the frame stream");

        const Size dimensions = {
            option("NUCLEAR_PROJECTM_WIDTH", 720, 480, 960),
            option("NUCLEAR_PROJECTM_HEIGHT", 405, 270, 540)
        };
        Graphics graphics(dimensions);
        projectM::Settings settings;
        settings.windowWidth = dimensions.width;
        settings.windowHeight = dimensions.height;
        settings.fps = Fps;
        settings.presetDuration = option("NUCLEAR_PROJECTM_DURATION", 38, 10, 120);
        settings.smoothPresetDuration = option("NUCLEAR_PROJECTM_TRANSITION", 4, 0, 12);
        settings.shuffleEnabled = true;
        const char *collection = std::getenv("NUCLEAR_PROJECTM_COLLECTION");
        settings.presetURL = collection ? collection : "/usr/share/projectM/presets/presets_projectM";
        settings.datadir = "/usr/share/projectM";
        settings.titleFontURL = settings.menuFontURL =
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
        Engine engine(settings);
        if (engine.getPlaylistSize() > 0) {
            const char *preset = std::getenv("NUCLEAR_PROJECTM_PRESET");
            unsigned int index = 0;
            if (preset && *preset) {
                for (; index < engine.getPlaylistSize(); ++index) {
                    if (std::filesystem::path(engine.getPresetURL(index)).filename() == preset)
                        break;
                }
            } else {
                index = engine.getPlaylistSize();
            }
            if (index < engine.getPlaylistSize())
                engine.selectPreset(index);
            else if (test)
                engine.selectPreset(0);
            else
                engine.selectRandom(true);
            engine.setPresetLock(option("NUCLEAR_PROJECTM_LOCK", 0, 0, 1));
            if (engine.selectedPresetIndex(index))
                engine.announce(index);
        }
        std::unique_ptr<Capture> audio;
        if (!test)
            audio = std::make_unique<Capture>(std::stoul(argv[1]), argv[2]);

        std::vector<unsigned char> pixels(dimensions.width * dimensions.height * 3);
        auto next = std::chrono::steady_clock::now();
        for (unsigned int frame = 0; !test || frame < 60; frame++) {
            if (audio) {
                audio->feed(engine.pcm());
            } else {
                // A short signal for testing the renderer without any music or capture.
                std::array<float, SampleRate / Fps * 2> pcm;
                for (std::size_t i = 0; i < pcm.size(); i++)
                    pcm[i] = 0.3f * std::sin((frame * pcm.size() + i) * 0.014)
                        * std::max(0.0, std::cos((frame * pcm.size() + i) * 0.00005));
                engine.pcm()->addPCMfloat_2ch(pcm.data(), pcm.size());
            }
            engine.renderFrame();
            encode(output.get(), pixels, dimensions);
            if (ferror(output.get()))
                break;
            next = std::max(next + std::chrono::milliseconds(1000 / Fps), std::chrono::steady_clock::now());
            std::this_thread::sleep_until(next);
        }
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
