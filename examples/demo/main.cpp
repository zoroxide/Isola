// Isola demo: walk around the old town, the procedural islands and the Sponza palace.
//
//   isola-demo [--windowed] [--map <name>] [--sky <name>] [--resources <dir>]
//
// In the game: WASD move, mouse look, Space jump, Shift sprint, Tab settings panel, Esc pause menu.
// Demo keys:   1-9 switch map, N new island, T sun time-lapse, F3 print frame stats.

#include <isola/Isola.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

    struct Options {
        bool windowed = false;
        isola::Map map = isola::Map::OldTown;
        std::string sky = "qwantani_sunrise";   // any part of a panorama's file name
        std::filesystem::path resources = ".";  // folder holding shaders/ and assets/
        // Picture mode: stand at each pose in turn, save the view and exit
        std::filesystem::path shot;
        std::vector<std::array<float, 5>> poses;  // x, y, z, yaw, pitch
        int shotFrames = 90;                      // frames to wait at each pose (the eye adapts)
    };

    // The panorama in <assets>/panoramas whose file name contains `name`
    std::filesystem::path findPanorama(const std::filesystem::path& assets, const std::string& name) {
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(assets / "panoramas", error)) {
            const std::string file = entry.path().filename().string();
            if (entry.path().extension() == ".hdr" && file.find(name) != std::string::npos) {
                return entry.path();
            }
        }
        throw std::invalid_argument("no panorama matches: " + name);
    }

    void printUsage() {
        std::cout << "Usage: isola-demo [--windowed] [--map <name>] [--sky <name>] [--resources <dir>]\n"
                     "                  [--shot <file.bmp> [--pose x,y,z,yaw,pitch]... [--frames <n>]]\n"
                     "  --sky   any part of a file name in assets/panoramas, e.g. --sky night\n"
                     "  --shot  save the view (from each --pose, or from the start point) and exit\n\nMaps:\n";
        for (isola::Map map : isola::kAllMaps) {
            std::cout << "  " << isola::toString(map) << '\n';
        }
    }

    Options parseArguments(int argc, char** argv) {
        Options options;
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg = argv[i];
            auto value = [&]() -> std::string_view {
                if (i + 1 >= argc) {
                    throw std::invalid_argument(std::string(arg) + " needs a value");
                }
                return argv[++i];
            };
            if (arg == "--windowed") {
                options.windowed = true;
            } else if (arg == "--map") {
                const std::string_view name = value();
                const auto map = isola::mapFromName(name);
                if (!map) {
                    throw std::invalid_argument("unknown map: " + std::string(name));
                }
                options.map = *map;
            } else if (arg == "--sky") {
                options.sky = value();
            } else if (arg == "--resources") {
                options.resources = value();
            } else if (arg == "--shot") {
                options.shot = value();
            } else if (arg == "--frames") {
                options.shotFrames = std::max(2, std::stoi(std::string(value())));
            } else if (arg == "--pose") {
                std::array<float, 5> pose{};
                std::istringstream numbers{ std::string(value()) };
                std::string number;
                for (std::size_t k = 0; k < pose.size() && std::getline(numbers, number, ','); ++k) {
                    pose[k] = std::stof(number);
                }
                options.poses.push_back(pose);
            } else if (arg == "--help" || arg == "-h") {
                printUsage();
                std::exit(EXIT_SUCCESS);
            } else {
                throw std::invalid_argument("unknown option: " + std::string(arg));
            }
        }
        return options;
    }

    // Moves the sun through a day while the time-lapse is on
    class SunCycle {
    public:
        void toggle(isola::Engine& engine) {
            enabled_ = !enabled_;
            if (!enabled_) {
                engine.useSunFromSky();
            }
        }

        void update(isola::Engine& engine, float dt) {
            if (!enabled_) {
                return;
            }
            constexpr float kDegreesPerSecond = 6.0f;  // a whole day in a minute
            hourAngle_ = std::fmod(hourAngle_ + kDegreesPerSecond * dt, 360.0f);
            isola::SunSettings sun;
            sun.elevation = 65.0f * std::sin(hourAngle_ * 3.14159265f / 180.0f);
            sun.azimuth = 90.0f + hourAngle_;
            sun.intensity = sun.elevation > 0.0f ? 1.0f : 0.15f;  // a dim, moonlit night
            engine.setSun(sun);
        }

    private:
        bool enabled_ = false;
        float hourAngle_ = 30.0f;
    };

    void printStats(const isola::Engine& engine) {
        const isola::FrameStats stats = engine.stats();
        const isola::PlayerState player = engine.player();
        std::cout << isola::toString(engine.currentMap()) << ": " << stats.fps << " fps, GPU " << stats.gpuMs << " ms, render scale "
                  << static_cast<int>(stats.renderScale * 100.0f) << "%, player at (" << player.position.x << ", " << player.position.y
                  << ", " << player.position.z << ")\n";
    }

}  // namespace

int main(int argc, char** argv) try {
    const Options options = parseArguments(argc, argv);

    isola::EngineConfig config;
    config.window.title = "Isola Demo";
    config.window.fullscreen = !options.windowed;
    config.paths.shaders = options.resources / "shaders";
    config.paths.assets = options.resources / "assets";
    config.startMap = options.map;
    config.sky = findPanorama(config.paths.assets, options.sky);

    isola::Engine engine{ config };
    std::cout << "Isola " << ISOLA_VERSION_STRING << " - " << isola::toString(engine.currentMap())
              << ". Keys: 1-9 maps, N new island, T sun time-lapse, F3 stats, Tab settings, Esc menu\n";

    SunCycle sunCycle;

    engine.onKey([&](isola::Engine& e, isola::Key key, isola::KeyAction action) {
        if (action != isola::KeyAction::Press || e.paused()) {
            return;
        }
        const int digit = static_cast<int>(key) - static_cast<int>(isola::Key::Num1);
        if (digit >= 0 && digit < static_cast<int>(isola::kAllMaps.size())) {
            e.loadMap(isola::kAllMaps[static_cast<std::size_t>(digit)]);
            return;
        }
        switch (key) {
            case isola::Key::N:  // the same island type, a new random layout
                if (isola::isIsland(e.currentMap())) {
                    e.terrain().seed += 1;
                    e.regenerateWorld();
                }
                break;
            case isola::Key::T: sunCycle.toggle(e); break;
            case isola::Key::F3: printStats(e); break;
            default: break;
        }
    });

    // Picture mode: one file per pose ("town.bmp", "town-2.bmp", ...), then exit
    std::size_t shotIndex = 0;
    int shotWait = 0;
    auto takePictures = [&](isola::Engine& e) {
        const std::size_t total = std::max<std::size_t>(1, options.poses.size());
        if (shotWait == 0 && shotIndex < options.poses.size()) {
            const auto& p = options.poses[shotIndex];
            e.teleport({ p[0], p[1], p[2] }, p[3], p[4]);
        }
        if (++shotWait < options.shotFrames) {
            return;
        }
        if (shotWait == options.shotFrames) {
            std::filesystem::path file = options.shot;
            if (shotIndex > 0) {
                file.replace_filename(file.stem().string() + "-" + std::to_string(shotIndex + 1) + file.extension().string());
            }
            printStats(e);
            e.saveScreenshot(file);
            return;
        }
        shotWait = 0;  // the frame after the picture
        if (++shotIndex >= total) {
            e.quit();
        }
    };

    engine.onUpdate([&](isola::Engine& e, const isola::FrameInfo& frame) {
        sunCycle.update(e, frame.deltaTime);
        if (!options.shot.empty()) {
            takePictures(e);
        }
    });

    engine.run();
    return EXIT_SUCCESS;
} catch (const isola::Error& error) {
    std::cerr << error.what() << '\n';
    return EXIT_FAILURE;
} catch (const std::exception& error) {
    std::cerr << "isola-demo: " << error.what() << '\n';
    printUsage();
    return EXIT_FAILURE;
}
