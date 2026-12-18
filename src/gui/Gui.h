#pragma once

#include <string>

struct GLFWwindow;
struct ImFont;

namespace isola::detail {

    class EngineCore;

    // The engine's user interface, drawn with Dear ImGui: the HUD (minimap, oxygen), the pause menu
    // with the player's settings (Esc), the engine's control panel (Tab) and the loading / benchmark
    // message. Everything shares one look: a warm dark theme, a serif face for titles and menu
    // entries and a sans face for text (see loadFonts for where the fonts come from).
    class GUI {
    public:
        explicit GUI(EngineCore* engine);
        ~GUI();

        // Initialize ImGui using the provided GLFWwindow. Call after the
        // OpenGL context and window are created.
        bool init(GLFWwindow* window);

        // Render the GUI for one frame. Should be called every frame before
        // swap buffers.
        void render();
        // A centred message drawn on top of the current frame (used while benchmarking the GPU / loading a map)
        void renderOverlayMessage(const std::string& text,
                                  const std::string& detail = "This runs once per GPU / driver (saved in graphics.cfg).");

    private:
        void applyStyle();
        // Fonts: <assets>/fonts/title.ttf and body.ttf when present, else a serif / sans face of the
        // system, else ImGui's built-in font
        void loadFonts();
        // The pause menu: a dimmed, letterboxed scene with the entries down the left side. Its
        // Settings (Sound, Graphics, Map) are screens of the same menu: rows with a value to change.
        // Mouse, or Up / Down (W / S), Left / Right (A / D) and Enter.
        void drawPauseMenu();
        void drawControlPanel();
        void drawHud();
        void drawTerrainPanel();
        void drawSkyPanel();
        void drawMinimap();
        void drawFoliagePanel();
        void drawGraphicsPanel();
        void drawVillagePanel();
        void drawMapPanel();
        EngineCore* engine_;
        GLFWwindow* window_;
        bool initialized_;

        ImFont* bodyFont_ = nullptr;
        ImFont* titleFont_ = nullptr;

        // Pause menu animation and selection
        static constexpr int kMaxMenuItems = 16;
        int pauseShown_ = -1;  // the screen drawn last frame (-1: none)
        int pauseSelected_ = 0;
        float pauseFade_ = 0.0f;   // 0..1: backdrop fading in
        float screenFade_ = 0.0f;  // 0..1: the current screen's text sliding in
        float itemGlow_[kMaxMenuItems] = {};
    };

}  // namespace isola::detail
