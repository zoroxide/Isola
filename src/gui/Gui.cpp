#include "Gui.h"
#include "../EngineCore.h"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <GLFW/glfw3.h>
#include <iostream>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

namespace isola::detail {

    namespace {
        // The palette of the whole interface: parchment text and a muted gold accent on warm charcoal
        const ImVec4 kInk{ 0.055f, 0.050f, 0.045f, 1.0f };
        const ImVec4 kParchment{ 0.94f, 0.91f, 0.84f, 1.0f };
        const ImVec4 kMuted{ 0.66f, 0.62f, 0.56f, 1.0f };
        const ImVec4 kGold{ 0.84f, 0.70f, 0.43f, 1.0f };

        ImVec4 alpha(const ImVec4& c, float a) {
            return ImVec4(c.x, c.y, c.z, c.w * a);
        }
        ImU32 color(const ImVec4& c, float a = 1.0f) {
            return ImGui::ColorConvertFloat4ToU32(alpha(c, std::clamp(a, 0.0f, 1.0f)));
        }
        ImVec4 mix(const ImVec4& a, const ImVec4& b, float t) {
            return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
        }
        float easeOut(float t) {
            t = 1.0f - std::clamp(t, 0.0f, 1.0f);
            return 1.0f - t * t * t;
        }
        // Layout unit: the interface is designed for a 720 px high window and scales with it
        float uiScale() {
            return std::clamp(ImGui::GetIO().DisplaySize.y / 720.0f, 0.75f, 3.0f);
        }
    }  // namespace

    GUI::GUI(EngineCore* engine) : engine_(engine), window_(nullptr), initialized_(false) {}

    GUI::~GUI() {
        if (initialized_) {
            ImGui_ImplOpenGL3_Shutdown();
            ImGui_ImplGlfw_Shutdown();
            ImGui::DestroyContext();
        }
    }

    bool GUI::init(GLFWwindow* window) {
        if (initialized_) {
            return true;
        }
        window_ = window;

        // Create ImGui context
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        (void)io;

        applyStyle();
        loadFonts();

        // Backends
        if (!ImGui_ImplGlfw_InitForOpenGL(window_, true)) {
            std::cerr << "Failed to init ImGui GLFW backend" << std::endl;
            return false;
        }

        if (!ImGui_ImplOpenGL3_Init("#version 330")) {
            std::cerr << "Failed to init ImGui OpenGL3 backend" << std::endl;
            return false;
        }

        initialized_ = true;
        return true;
    }

    void GUI::applyStyle() {
        ImGui::StyleColorsDark();
        ImGuiStyle& st = ImGui::GetStyle();
        st.WindowRounding = 8.0f;
        st.ChildRounding = 6.0f;
        st.FrameRounding = 5.0f;
        st.PopupRounding = 6.0f;
        st.GrabRounding = 5.0f;
        st.ScrollbarRounding = 8.0f;
        st.TabRounding = 5.0f;
        st.WindowPadding = ImVec2(16.0f, 14.0f);
        st.FramePadding = ImVec2(8.0f, 5.0f);
        st.ItemSpacing = ImVec2(9.0f, 7.0f);
        st.ItemInnerSpacing = ImVec2(7.0f, 5.0f);
        st.ScrollbarSize = 12.0f;
        st.GrabMinSize = 12.0f;
        st.WindowBorderSize = 1.0f;
        st.FrameBorderSize = 0.0f;
        st.WindowTitleAlign = ImVec2(0.5f, 0.5f);
        st.SeparatorTextBorderSize = 1.0f;

        ImVec4* c = st.Colors;
        c[ImGuiCol_Text] = kParchment;
        c[ImGuiCol_TextDisabled] = kMuted;
        c[ImGuiCol_WindowBg] = alpha(kInk, 0.93f);
        c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_PopupBg] = alpha(kInk, 0.97f);
        c[ImGuiCol_Border] = alpha(kGold, 0.22f);
        c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_FrameBg] = ImVec4(1.0f, 0.96f, 0.88f, 0.07f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(1.0f, 0.96f, 0.88f, 0.12f);
        c[ImGuiCol_FrameBgActive] = ImVec4(1.0f, 0.96f, 0.88f, 0.17f);
        c[ImGuiCol_TitleBg] = alpha(kInk, 0.96f);
        c[ImGuiCol_TitleBgActive] = ImVec4(0.13f, 0.11f, 0.09f, 0.98f);
        c[ImGuiCol_TitleBgCollapsed] = alpha(kInk, 0.75f);
        c[ImGuiCol_MenuBarBg] = alpha(kInk, 0.96f);
        c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0.18f);
        c[ImGuiCol_ScrollbarGrab] = alpha(kGold, 0.30f);
        c[ImGuiCol_ScrollbarGrabHovered] = alpha(kGold, 0.50f);
        c[ImGuiCol_ScrollbarGrabActive] = alpha(kGold, 0.70f);
        c[ImGuiCol_CheckMark] = kGold;
        c[ImGuiCol_CheckboxSelectedBg] = alpha(kGold, 0.20f);
        c[ImGuiCol_SliderGrab] = alpha(kGold, 0.50f);  // the value is printed over the grab: keep it readable
        c[ImGuiCol_SliderGrabActive] = ImVec4(0.96f, 0.84f, 0.58f, 1.0f);
        c[ImGuiCol_Button] = alpha(kGold, 0.18f);
        c[ImGuiCol_ButtonHovered] = alpha(kGold, 0.34f);
        c[ImGuiCol_ButtonActive] = alpha(kGold, 0.50f);
        c[ImGuiCol_Header] = alpha(kGold, 0.14f);
        c[ImGuiCol_HeaderHovered] = alpha(kGold, 0.26f);
        c[ImGuiCol_HeaderActive] = alpha(kGold, 0.36f);
        c[ImGuiCol_Separator] = ImVec4(1.0f, 0.96f, 0.88f, 0.10f);
        c[ImGuiCol_SeparatorHovered] = alpha(kGold, 0.45f);
        c[ImGuiCol_SeparatorActive] = alpha(kGold, 0.70f);
        c[ImGuiCol_ResizeGrip] = alpha(kGold, 0.15f);
        c[ImGuiCol_ResizeGripHovered] = alpha(kGold, 0.40f);
        c[ImGuiCol_ResizeGripActive] = alpha(kGold, 0.65f);
        c[ImGuiCol_PlotHistogram] = kGold;
        c[ImGuiCol_PlotHistogramHovered] = ImVec4(0.96f, 0.84f, 0.58f, 1.0f);
        c[ImGuiCol_PlotLines] = kGold;
        c[ImGuiCol_PlotLinesHovered] = ImVec4(0.96f, 0.84f, 0.58f, 1.0f);
        c[ImGuiCol_Tab] = alpha(kGold, 0.10f);
        c[ImGuiCol_TabHovered] = alpha(kGold, 0.32f);
        c[ImGuiCol_TabSelected] = alpha(kGold, 0.24f);
        c[ImGuiCol_TabSelectedOverline] = kGold;
        c[ImGuiCol_TabDimmed] = alpha(kGold, 0.06f);
        c[ImGuiCol_TabDimmedSelected] = alpha(kGold, 0.16f);
        c[ImGuiCol_TabDimmedSelectedOverline] = alpha(kGold, 0.50f);
        c[ImGuiCol_TableHeaderBg] = ImVec4(0.13f, 0.11f, 0.09f, 1.0f);
        c[ImGuiCol_TableBorderStrong] = alpha(kGold, 0.30f);
        c[ImGuiCol_TableBorderLight] = alpha(kGold, 0.14f);
        c[ImGuiCol_TableRowBgAlt] = ImVec4(1.0f, 0.96f, 0.88f, 0.03f);
        c[ImGuiCol_TreeLines] = ImVec4(1.0f, 0.96f, 0.88f, 0.14f);
        c[ImGuiCol_InputTextCursor] = kParchment;
        c[ImGuiCol_TextLink] = kGold;
        c[ImGuiCol_DragDropTarget] = kGold;
        c[ImGuiCol_NavWindowingHighlight] = alpha(kGold, 0.70f);
        c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.55f);
        c[ImGuiCol_TextSelectedBg] = alpha(kGold, 0.35f);
        c[ImGuiCol_NavCursor] = alpha(kGold, 0.80f);
    }

    void GUI::loadFonts() {
        namespace fs = std::filesystem;
        ImGuiIO& io = ImGui::GetIO();

        std::vector<fs::path> systemDirs;
#if defined(_WIN32)
        if (const char* windir = std::getenv("WINDIR")) {
            systemDirs.push_back(fs::path(windir) / "Fonts");
        }
        systemDirs.push_back("C:/Windows/Fonts");
#elif defined(__APPLE__)
        systemDirs = { "/System/Library/Fonts/Supplemental", "/Library/Fonts" };
#else
        systemDirs = { "/usr/share/fonts/truetype/dejavu", "/usr/share/fonts/truetype/liberation", "/usr/share/fonts/TTF",
                       "/usr/share/fonts/dejavu",          "/usr/share/fonts/dejavu-serif-fonts",  "/usr/share/fonts/dejavu-sans-fonts",
                       "/usr/share/fonts/liberation",      "/usr/share/fonts/liberation-serif",    "/usr/share/fonts/liberation-sans" };
#endif
        // A game ships its own fonts as <assets>/fonts/<own>; otherwise the first of `names` the system has
        auto find = [&](const char* own, std::initializer_list<const char*> names) -> std::string {
            std::error_code ec;
            fs::path p = engine_->assetPath(fs::path("fonts") / own);
            if (fs::is_regular_file(p, ec)) {
                return p.string();
            }
            for (const char* name : names) {
                for (const fs::path& dir : systemDirs) {
                    p = dir / name;
                    if (fs::is_regular_file(p, ec)) {
                        return p.string();
                    }
                }
            }
            return {};
        };
        const std::string body =
            find("body.ttf", { "segoeui.ttf", "Arial.ttf", "arial.ttf", "DejaVuSans.ttf", "LiberationSans-Regular.ttf" });
        const std::string title = find(
            "title.ttf", { "georgia.ttf", "Georgia.ttf", "constan.ttf", "times.ttf", "DejaVuSerif.ttf", "LiberationSerif-Regular.ttf" });

        // Fonts are rasterised on demand at whatever size they are drawn, so one entry per face is enough
        if (!body.empty()) {
            bodyFont_ = io.Fonts->AddFontFromFileTTF(body.c_str());
        }
        if (!bodyFont_) {
            bodyFont_ = io.Fonts->AddFontDefaultVector();
        }
        if (!title.empty()) {
            titleFont_ = io.Fonts->AddFontFromFileTTF(title.c_str());
        }
        if (!titleFont_) {
            titleFont_ = bodyFont_;
        }
        io.FontDefault = bodyFont_;
        ImGui::GetStyle().FontSizeBase = 16.0f;
    }

    // Lists loadable skies: equirect images in <assets>/panoramas + <assets>/skybox, and cube-face folders
    static std::vector<std::string> scanSkies(const EngineCore& engine) {
        namespace fs = std::filesystem;
        std::vector<std::string> out;
        std::error_code ec;
        for (const auto& dir : { engine.assetPath("panoramas"), engine.assetPath("skybox") }) {
            for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
                const fs::path& p = it->path();
                std::string ext = p.extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
                if (it->is_directory(ec)) {
                    if (fs::exists(p / "right.png", ec) || fs::exists(p / "right.bmp", ec) || fs::exists(p / "right.jpg", ec)) {
                        out.push_back(p.string());
                    }
                } else if (ext == ".hdr" || ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp") {
                    // Skip helper images that are not panoramas
                    std::string name = p.filename().string();
                    if (name.find("UV") != std::string::npos || name == "pz.png") {
                        continue;
                    }
                    out.push_back(p.string());
                }
            }
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    void GUI::drawSkyPanel() {
        if (!ImGui::CollapsingHeader("Sky / Panorama", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }

        static std::vector<std::string> skies = scanSkies(*engine_);
        static int selected = -1;
        const std::string& current = engine_->getPanoramaPath();
        if (selected < 0) {
            for (size_t i = 0; i < skies.size(); ++i) {
                if (skies[i] == current) {
                    selected = (int)i;
                }
            }
        }

        auto label = [](const std::string& p) { return std::filesystem::path(p).filename().string(); };
        std::string preview = selected >= 0 && selected < (int)skies.size()
                                  ? label(skies[selected])
                                  : (current.empty() ? std::string("Procedural sky") : label(current));
        if (ImGui::BeginCombo("Sky", preview.c_str())) {
            if (ImGui::Selectable("Procedural sky", current.empty())) {
                engine_->panorama("");
                selected = -1;
            }
            for (size_t i = 0; i < skies.size(); ++i) {
                bool isSel = (int)i == selected;
                if (ImGui::Selectable(label(skies[i]).c_str(), isSel)) {
                    if (engine_->panorama(skies[i])) {
                        selected = (int)i;
                    }
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", skies[i].c_str());
                }
                if (isSel) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("Rescan")) {
            skies = scanSkies(*engine_);
            selected = -1;
        }

        // Manual path (folder with right/left/top/bottom/front/back, or a single equirect image)
        static char pbuf[512] = "";
        ImGui::InputTextWithHint("##skypath", "custom path (.hdr/.png/.jpg or cube-face folder)", pbuf, sizeof(pbuf));
        ImGui::SameLine();
        if (ImGui::Button("Load")) {
            if (engine_->panorama(pbuf)) {
                selected = -1;
            }
        }

        Skybox& sky = engine_->sky();
        if (sky.hasCubemap()) {
            ImGui::TextDisabled("%s panorama%s", sky.isHDR() ? "HDR" : "LDR", sky.analysis().hasSun ? " - sun detected" : "");
            ImGui::SliderFloat("Sky Exposure", &sky.exposure, 0.02f, 8.0f, "%.3f", ImGuiSliderFlags_Logarithmic);
            ImGui::SameLine();
            if (ImGui::SmallButton("Auto")) {
                sky.exposure = sky.analysis().autoExposure;
            }
            ImGui::SliderFloat("Daylight", &sky.daylight, 0.0f, 1.0f, "%.2f");
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Time of day the sky shows: 0 night, 0.2 dusk, 0.5 sunrise, 1 day.\nDark skies are drawn dark and light "
                                  "the island dimly.");
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Auto##daylight")) {
                sky.daylight = sky.analysis().daylight;
            }
            ImGui::SliderFloat("Rotation", &sky.rotationDeg, 0.0f, 360.0f, "%.0f deg");
            ImGui::SliderFloat("Blur", &sky.blur, 0.0f, 6.0f);
            ImGui::Checkbox("Sun & light from sky", &engine_->sunFromSky());
            if (!engine_->sunFromSky()) {
                ImGui::SliderFloat("Sun Elevation", &engine_->sunElevation(), -5.0f, 90.0f, "%.0f deg");
                ImGui::SliderFloat("Sun Direction", &engine_->sunAzimuth(), 0.0f, 360.0f, "%.0f deg");
                ImGui::SliderFloat("Sun Intensity", &engine_->sunIntensity(), 0.1f, 2.0f);
                ImGui::ColorEdit3("Sun Colour", &engine_->sunTint().x);
            }
            ImGui::SameLine();
            ImGui::Checkbox("Fog from sky", &engine_->fogFromSky());
        }
        ImGui::Checkbox("Fill below horizon", &sky.horizonFill);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Hide the panorama's floor behind the horizon haze");
        }

        ImGui::Checkbox("Procedural Clouds", &engine_->cloudEnabled());
        if (engine_->cloudEnabled()) {
            ImGui::SliderFloat("Cloud Speed", &engine_->cloudSpeed(), 0.0f, 0.5f);
            ImGui::SliderFloat("Cloud Scale", &engine_->cloudScale(), 0.2f, 4.0f);
            ImGui::SliderFloat("Cloud Opacity", &engine_->cloudOpacity(), 0.0f, 1.0f);
        }
    }

    void GUI::renderOverlayMessage(const std::string& text, const std::string& detail) {
        if (!initialized_) {
            return;
        }
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        const float s = uiScale();
        ImGui::SetNextWindowBgAlpha(0.82f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(30.0f * s, 20.0f * s));
        ImGui::Begin("##overlay", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
        ImGui::PushFont(titleFont_, 24.0f * s);
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopFont();
        if (!detail.empty()) {
            ImGui::PushFont(nullptr, 14.0f * s);
            ImGui::TextDisabled("%s", detail.c_str());
            ImGui::PopFont();
        }
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }

    void GUI::drawGraphicsPanel() {
        if (!ImGui::CollapsingHeader("Graphics & Performance", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        GraphicsSettings& G = engine_->graphics();
        const GpuInfo& gpu = engine_->gpu();
        ImGui::TextWrapped("GPU: %s", gpu.renderer.c_str());
        ImGui::TextDisabled("%s, %s, OpenGL %s", gpu.vendorName().c_str(),
                            gpu.vramMB > 0 ? (std::to_string(gpu.vramMB) + " MB").c_str() : "VRAM unknown", gpu.version.c_str());
        int tier = G.tier;
        const char* tiers[] = { "Potato", "Low", "Medium", "High" };
        if (ImGui::Combo("Quality", &tier, tiers, 4)) {
            engine_->applyTier(tier, "chosen in the settings");
        }
        ImGui::Checkbox("Adapt quality to the GPU automatically", &G.autoTier);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Drops to a lower tier when even the lowest resolution can't hold the target FPS");
        }
        if (!engine_->lastQualityChange().empty()) {
            ImGui::TextDisabled("Last change: %s", engine_->lastQualityChange().c_str());
        }
        if (ImGui::Button("Re-run GPU benchmark")) {
            engine_->requestBenchmark();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(details in gpu_report.txt)");

        // Live numbers: resolution scale and GPU time per pass
        const GpuTimers& T = engine_->gpuTimers();
        ImGui::Text("Render scale %.0f%%   GPU %.1f ms", engine_->renderScale() * 100.0f, T.totalMs());
        if (ImGui::TreeNode("GPU time per pass")) {
            for (const auto& n : T.names()) {
                ImGui::Text("%-12s %5.2f ms", n.c_str(), T.ms(n));
            }
            ImGui::Text("terrain triangles %d, trees %d full + %d billboards", engine_->terrainTriangles(), engine_->treesDrawn(),
                        engine_->impostorsDrawn());
            ImGui::TreePop();
        }

        ImGui::Checkbox("Auto Resolution", &G.autoResolution);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Lowers the 3D resolution when needed to hold the target FPS");
        }
        if (G.autoResolution) {
            ImGui::SliderFloat("Target FPS", &G.targetFps, 30.0f, 144.0f, "%.0f");
            ImGui::SliderFloat("Min Scale", &G.minScale, 0.4f, 1.0f, "%.2f");
        } else {
            ImGui::SliderFloat("Render Scale", &G.renderScale, 0.4f, 1.0f, "%.2f");
        }
        ImGui::SliderFloat("Terrain Detail (m)", &G.terrainLodDistance, 40.0f, 300.0f, "%.0f");

        if (ImGui::TreeNode("Lighting & Atmosphere")) {
            ImGui::Checkbox("Sun Shadows", &G.shadows);
            if (G.shadows) {
                ImGui::SliderFloat("Shadow Strength", &G.shadowStrength, 0.0f, 1.0f);
            }
            ImGui::SliderFloat("Valley Fog", &G.fogHeightDensity, 0.0f, 0.02f, "%.4f");
            ImGui::SliderFloat("Fog Height Falloff", &G.fogHeightFalloff, 0.005f, 0.2f, "%.3f");
            ImGui::SliderFloat("Sun Glow in Haze", &G.sunGlow, 0.0f, 1.0f);
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("Post Effects")) {
            ImGui::Checkbox("Bloom", &G.bloom);
            if (G.bloom) {
                ImGui::SliderFloat("Bloom Intensity", &G.bloomIntensity, 0.0f, 1.0f);
                ImGui::SliderFloat("Bloom Threshold", &G.bloomThreshold, 0.5f, 1.2f);
            }
            ImGui::Checkbox("Sun Rays", &G.godRays);
            if (G.godRays) {
                ImGui::SliderFloat("Sun Ray Intensity", &G.godRayIntensity, 0.0f, 1.5f);
            }
            ImGui::Checkbox("Ambient Occlusion", &G.ambientOcclusion);
            if (G.ambientOcclusion) {
                ImGui::SliderFloat("AO Strength", &G.aoStrength, 0.0f, 1.0f);
                ImGui::SliderFloat("AO Radius (m)", &G.aoRadius, 0.2f, 2.5f);
            }
            ImGui::Checkbox("Lens Flare", &G.lensFlare);
            if (G.lensFlare) {
                ImGui::SliderFloat("Flare Intensity", &G.lensFlareIntensity, 0.0f, 1.5f);
            }
            ImGui::SliderFloat("Lens Dirt", &G.lensDirt, 0.0f, 1.5f);
            ImGui::SliderFloat("Film Look", &G.filmLook, 0.0f, 1.0f);
            ImGui::SliderFloat("Film Grain", &G.filmGrain, 0.0f, 0.08f, "%.3f");
            ImGui::SliderFloat("Chromatic Aberration", &G.chromaticAberration, 0.0f, 1.5f);
            ImGui::Checkbox("FXAA (anti-aliasing)", &G.fxaa);
            ImGui::SliderFloat("Sharpen", &G.sharpen, 0.0f, 1.0f);
            ImGui::Checkbox("Vignette", &G.vignette);
            ImGui::Checkbox("Underwater Wobble", &G.underwaterWobble);
            ImGui::SliderFloat("Exposure", &G.exposure, 0.5f, 1.8f);
            ImGui::SliderFloat("Contrast", &G.contrast, 0.8f, 1.4f);
            ImGui::SliderFloat("Saturation", &G.saturation, 0.5f, 1.6f);
            ImGui::SliderFloat("Warmth", &G.warmth, -0.2f, 0.2f);
            ImGui::TreePop();
        }
    }

    void GUI::drawMapPanel() {
        if (!ImGui::CollapsingHeader("Map", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        int current = engine_->currentMap();
        if (ImGui::BeginCombo("Current Map", EngineCore::mapName(current))) {
            bool wasIsland = false;
            for (size_t row = 0; row < kAllMaps.size(); ++row) {  // menu order
                const int i = static_cast<int>(kAllMaps[row]);
                if (row > 0 && isIsland(kAllMaps[row]) != wasIsland) {
                    ImGui::Separator();  // between the islands and the maps made of models
                }
                wasIsland = isIsland(kAllMaps[row]);
                if (ImGui::Selectable(EngineCore::mapName(i), i == current)) {
                    engine_->requestMap(i);
                }
                if (i == current) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        if (!engine_->inScene()) {
            ImGui::TextDisabled("Procedural island (a new one per seed)");
            return;
        }
        const StaticScene& s = engine_->scene();
        if (engine_->inTown()) {
            const Town& town = engine_->town();
            ImGui::TextDisabled("%d models placed %d times, %d in view", town.modelCount(), town.placementCount(),
                                town.lastVisiblePlacements());
            ImGui::TextDisabled("%d triangles, %d textures, %d draws", s.triangleCount(), town.textureCount(), s.lastDrawCalls());
        } else {
            ImGui::TextDisabled("Crytek Sponza: %d triangles, %d materials, %d draws", s.triangleCount(), s.materialCount(),
                                s.lastDrawCalls());
        }
        ImGui::SliderFloat("Bounce Light", &engine_->sponzaIndirect(), 0.0f, 3.0f);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(engine_->inTown() ? "Sunlight reflected off the streets and walls into the rooms (baked once)"
                                                : "Sunlight reflected off the walls and floor (baked; re-baked when the sun moves)");
        }
        if (engine_->inSponza() && engine_->sponza().bakingIndirect()) {
            ImGui::SameLine();
            ImGui::TextDisabled("baking...");
        }
        ImGui::Checkbox("Eye adaptation", &engine_->sponzaAutoExposure());
        ImGui::SameLine();
        ImGui::TextDisabled("exposure x%.2f", engine_->sponzaExposure());
        if (ImGui::Button(engine_->inTown() ? "Back to the square" : "Back to the entrance")) {
            engine_->teleportToSpawn();
        }
        ImGui::TextDisabled("Tip: Sky / Panorama -> turn off 'Sun & light from sky' to move the sun");
    }

    void GUI::drawVillagePanel() {
        if (!ImGui::CollapsingHeader("Village", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        const Village& v = engine_->village();
        if (!v.active()) {
            ImGui::TextDisabled("No village on this terrain (needs a dry, gentle site)");
        } else {
            ImGui::Text("%d houses, %d streets, %d lights", v.houseCount(), (int)v.streets().size(), (int)v.lights().size());
            if (ImGui::Button("Go to the village")) {
                engine_->teleportToVillage();
            }
        }
        ImGui::Checkbox("Lamps, lanterns & fires", &engine_->villageLamps());
        ImGui::SliderFloat("Light Intensity", &engine_->lampIntensity(), 0.0f, 3.0f);
        if (ImGui::Button("New village (new seed)")) {
            engine_->terrainParams().seed += 1;
            engine_->regenerateVillage();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Regenerates the island with the next seed (the village is planned into the terrain)");
        }
    }

    void GUI::drawFoliagePanel() {
        if (!ImGui::CollapsingHeader("Grass & Trees", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        FoliageParams& F = engine_->foliageParams();
        ImGui::Checkbox("Grass", &F.grassEnabled);
        if (F.grassEnabled) {
            ImGui::SliderFloat("Grass Density", &F.grassDensity, 0.3f, 2.5f, "%.1fx");
            ImGui::SliderFloat("Grass Distance (m)", &F.grassRadius, 12.0f, 90.0f, "%.0f");
            ImGui::SliderFloat("Grass Height (m)", &F.grassHeight, 0.15f, 1.5f);
            ImGui::Checkbox("Wildflowers", &F.flowers);
        }
        ImGui::SliderFloat("Wind Strength", &F.windStrength, 0.0f, 2.0f);
        ImGui::Separator();
        bool replant = ImGui::Checkbox("Trees", &F.treesEnabled);
        if (F.treesEnabled) {
            replant |= ImGui::SliderFloat("Forest Density", &F.treeDensity, 0.0f, 1.0f) && !ImGui::IsMouseDown(0);
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                replant = true;
            }
            ImGui::SliderFloat("Tree Draw Distance (m)", &F.treeDistance, 100.0f, 2000.0f, "%.0f");
            ImGui::SliderFloat("Full Detail Trees (m)", &F.treeDetailDistance, 20.0f, 400.0f, "%.0f");
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Beyond this distance trees are drawn as lit billboards (much faster)");
            }
            ImGui::Text("%d trees", engine_->getTreeCount());
            ImGui::SameLine();
            if (ImGui::SmallButton("Replant")) {
                replant = true;
            }
        }
        if (replant) {
            engine_->replantTrees();
        }
    }

    void GUI::drawTerrainPanel() {
        TerrainParams& P = engine_->terrainParams();
        static bool autoRegen = false;
        static int preset = 0;
        bool changed = false, force = false;

        if (!ImGui::CollapsingHeader("Procedural Terrain", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }

        int nPresets = 0;
        const char* const* names = islandPresetNames(nPresets);
        ImGui::Combo("Preset", &preset, names, nPresets);
        ImGui::SameLine();
        if (ImGui::Button("Apply")) {
            engine_->requestMap(preset);
        }

        ImGui::InputInt("Seed", &P.seed);
        ImGui::SameLine();
        if (ImGui::Button("Random")) {
            P.seed = (int)(ImGui::GetTime() * 1000.0) ^ (rand() & 0xffff);
            force = true;
        }

        if (ImGui::TreeNodeEx("Shape", ImGuiTreeNodeFlags_DefaultOpen)) {
            changed |= ImGui::SliderFloat("Frequency", &P.frequency, 0.001f, 0.02f, "%.4f", ImGuiSliderFlags_Logarithmic);
            changed |= ImGui::SliderInt("Octaves", &P.octaves, 1, 10);
            changed |= ImGui::SliderFloat("Persistence", &P.persistence, 0.2f, 0.8f);
            changed |= ImGui::SliderFloat("Lacunarity", &P.lacunarity, 1.5f, 3.5f);
            changed |= ImGui::SliderFloat("Ridged Mountains", &P.ridgeAmount, 0.0f, 1.0f);
            changed |= ImGui::SliderFloat("Domain Warp", &P.warpStrength, 0.0f, 200.0f);
            changed |= ImGui::SliderFloat("Height Curve", &P.heightPower, 0.5f, 3.5f);
            changed |= ImGui::SliderFloat("Terracing", &P.terraceStrength, 0.0f, 1.0f);
            changed |= ImGui::SliderInt("Terrace Steps", &P.terraceSteps, 2, 20);
            ImGui::TreePop();
        }
        if (ImGui::TreeNodeEx("Island", ImGuiTreeNodeFlags_DefaultOpen)) {
            changed |= ImGui::SliderFloat("Island Strength", &P.islandStrength, 0.0f, 1.0f);
            changed |= ImGui::SliderFloat("Island Size", &P.islandRadius, 0.1f, 0.6f);
            changed |= ImGui::SliderFloat("Coastline Roughness", &P.coastNoise, 0.0f, 1.5f);
            changed |= ImGui::SliderFloat("Ocean Depth", &P.seaDepth, 0.05f, 0.5f);
            changed |= ImGui::Checkbox("No Lakes (fill inland basins)", &P.fillLakes);
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("Size")) {
            if (ImGui::InputInt("Terrain Size", &engine_->terrainSize())) {
                engine_->terrainSize() = std::max(engine_->terrainSize(), 2);
            }
            ImGui::InputFloat("Terrain Scale", &engine_->terrainScale());
            ImGui::InputFloat("Height Scale", &engine_->heightScale());
            ImGui::InputFloat("Texture Tile", &engine_->textureTile());
            ImGui::TextDisabled("Applied on Regenerate Terrain");
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("Erosion")) {
            changed |= ImGui::SliderInt("Hydraulic Droplets", &P.erosionIterations, 0, 300000);
            changed |= ImGui::SliderFloat("Erode Strength", &P.erosionStrength, 0.0f, 1.0f);
            changed |= ImGui::SliderFloat("Deposit Strength", &P.depositStrength, 0.0f, 1.0f);
            changed |= ImGui::SliderInt("Thermal Passes", &P.thermalIterations, 0, 30);
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("Ocean")) {
            changed |= ImGui::Checkbox("Enable Ocean", &P.waterEnabled);
            changed |= ImGui::SliderFloat("Sea Level", &P.waterLevel, 0.0f, 0.9f);
            // Waves update live (no regeneration needed)
            ImGui::SliderFloat("Wave Height (m)", &P.waveHeight, 0.0f, 3.0f);
            ImGui::SliderFloat("Wave Length (m)", &P.waveLength, 8.0f, 120.0f);
            ImGui::SliderFloat("Choppiness", &P.choppiness, 0.0f, 1.0f);
            ImGui::SliderFloat("Wind Direction", &P.windAngle, 0.0f, 360.0f, "%.0f deg");
            ImGui::SliderFloat("Wave Speed", &P.waveSpeed, 0.0f, 3.0f);
            ImGui::SliderFloat("Water Opacity", &P.waterOpacity, 0.2f, 1.0f);
            ImGui::ColorEdit3("Shallow Color", &P.waterShallow.x);
            ImGui::ColorEdit3("Deep Color", &P.waterDeep.x);
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("Materials")) {
            ImGui::SliderFloat("Beach Width", &P.beachWidth, 0.0f, 0.15f);
            ImGui::SliderFloat("Rock Slope", &P.rockSlope, 0.05f, 0.9f);
            ImGui::SliderFloat("Snow Line", &P.snowLine, 0.2f, 1.2f);
            ImGui::SliderFloat("Snow Blend", &P.snowBlend, 0.01f, 0.4f);
            ImGui::SliderFloat("Texture Scale", &P.textureScale, 0.3f, 4.0f);
            ImGui::ColorEdit3("Grass Tint", &P.grassTint.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
            ImGui::ColorEdit3("Sand Tint", &P.sandTint.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
            ImGui::ColorEdit3("Rock Tint", &P.rockTint.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
            ImGui::ColorEdit3("Snow Tint", &P.snowTint.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("Atmosphere")) {
            ImGui::SliderFloat("Fog Density", &P.fogDensity, 0.0f, 0.01f, "%.4f");
            ImGui::ColorEdit3("Fog Color", &P.fogColor.x);
            ImGui::TreePop();
        }

        ImGui::Checkbox("Auto Regenerate (slow with erosion)", &autoRegen);
        // While dragging a slider just remember that something changed; rebuild on release
        static bool pending = false;
        if (changed && autoRegen) {
            pending = true;
        }
        if (!autoRegen) {
            pending = false;
        }
        bool rebuild = force || (pending && !ImGui::IsMouseDown(0));
        if (ImGui::Button("Regenerate Terrain")) {
            rebuild = true;
        }
        if (rebuild) {
            pending = false;
            engine_->regenerateTerrain();
        }
    }

    // Minimap: bottom-left, north up, the whole island with the player's position and view direction.
    // Press M to switch between small and large.
    void GUI::drawMinimap() {
        if (engine_->inScene()) {  // no island map in a town or a palace: just the footer
            ImGuiIO& io = ImGui::GetIO();
            ImGui::SetNextWindowPos(ImVec2(14.0f, io.DisplaySize.y - 14.0f), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
            ImGui::SetNextWindowBgAlpha(0.45f);
            ImGui::Begin("##mapfooter", nullptr,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoBringToFrontOnFocus);
            ImGui::TextDisabled("%s   %s menu   %.0f fps", EngineCore::mapName(engine_->currentMap()),
                                engine_->pauseMenuEnabled() ? "Esc" : "Tab", io.Framerate);
            ImGui::End();
            return;
        }
        const Terrain& terrain = engine_->terrain();
        GLuint tex = terrain.minimapTexture();
        if (!tex) {
            return;
        }

        static bool large = false;
        if (ImGui::IsKeyPressed(ImGuiKey_M, false) && !ImGui::GetIO().WantTextInput) {
            large = !large;
        }

        ImGuiIO& io = ImGui::GetIO();
        float size = std::floor(std::min(io.DisplaySize.x, io.DisplaySize.y) * (large ? 0.6f : 0.26f));
        const float margin = 14.0f, pad = 6.0f, footer = 18.0f;
        ImVec2 winPos(margin, io.DisplaySize.y - margin - size - 2 * pad - footer);
        ImGui::SetNextWindowPos(winPos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(size + 2 * pad, size + 2 * pad + footer), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.45f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
        ImGui::Begin("##minimap", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoBringToFrontOnFocus);

        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImVec2 p1(p0.x + size, p0.y + size);
        dl->AddImageRounded(ImTextureRef((ImTextureID)tex), p0, p1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 6.0f);
        dl->AddRect(p0, p1, IM_COL32(255, 255, 255, 90), 6.0f, 0, 1.5f);

        // World -> map. Texture u follows +X and v follows +Z, so north (-Z) is up.
        float half = terrain.getHalfExtent();
        const glm::vec3& pos = engine_->getPlayerPos();
        auto toMap = [&](float wx, float wz) {
            return ImVec2(p0.x + (wx / (2.0f * half) + 0.5f) * size, p0.y + (wz / (2.0f * half) + 0.5f) * size);
        };
        ImVec2 c = toMap(pos.x, pos.z);
        // The village: cobbled streets, the plaza and every house (roof colour), true to scale
        const Village& vil = engine_->village();
        if (vil.active()) {
            dl->PushClipRect(p0, p1, true);
            float px = size / (2.0f * half);
            float streetW = std::max(1.5f, 4.2f * px);
            for (const auto& st : vil.streets()) {
                std::vector<ImVec2> pts;
                for (const auto& q : st) {
                    pts.push_back(toMap(q.x, q.y));
                }
                dl->AddPolyline(pts.data(), (int)pts.size(), IM_COL32(205, 195, 175, 230), 0, streetW);
            }
            glm::vec3 vc = vil.center();
            dl->AddCircleFilled(toMap(vc.x, vc.z), std::max(2.5f, vil.plazaRadius() * px), IM_COL32(210, 200, 180, 235));
            for (const auto& hs : vil.mapHouses()) {
                glm::vec2 az(-hs.axisX.y, hs.axisX.x);
                glm::vec2 hx = hs.axisX * hs.half.x, hz = az * hs.half.y;
                ImVec2 q[4] = { toMap(hs.center.x - hx.x - hz.x, hs.center.y - hx.y - hz.y),
                                toMap(hs.center.x + hx.x - hz.x, hs.center.y + hx.y - hz.y),
                                toMap(hs.center.x + hx.x + hz.x, hs.center.y + hx.y + hz.y),
                                toMap(hs.center.x - hx.x + hz.x, hs.center.y - hx.y + hz.y) };
                ImU32 roof = IM_COL32((int)(glm::clamp(hs.roof.r, 0.0f, 1.0f) * 255), (int)(glm::clamp(hs.roof.g, 0.0f, 1.0f) * 255),
                                      (int)(glm::clamp(hs.roof.b, 0.0f, 1.0f) * 255), 255);
                dl->AddQuadFilled(q[0], q[1], q[2], q[3], roof);
                if (large) {
                    dl->AddQuad(q[0], q[1], q[2], q[3], IM_COL32(60, 30, 20, 160), 1.0f);
                }
            }
            if (!large) {
                dl->AddText(ImVec2(toMap(vc.x, vc.z).x + 6, toMap(vc.x, vc.z).y - 16), IM_COL32(255, 235, 190, 230), "Village");
            }
            dl->PopClipRect();
        }
        c.x = std::clamp(c.x, p0.x + 4.0f, p1.x - 4.0f);  // stay on the edge when out at sea
        c.y = std::clamp(c.y, p0.y + 4.0f, p1.y - 4.0f);

        // Facing direction (same convention as the camera: forward = (cos yaw, sin yaw) on XZ)
        float yaw = glm::radians(engine_->getYaw());
        ImVec2 f(std::cos(yaw), std::sin(yaw));
        ImVec2 r(-f.y, f.x);

        // View cone
        float fov = glm::radians(30.0f), reach = size * 0.16f;
        ImVec2 cl(c.x + (f.x * std::cos(fov) - f.y * std::sin(fov)) * reach, c.y + (f.y * std::cos(fov) + f.x * std::sin(fov)) * reach);
        ImVec2 cr(c.x + (f.x * std::cos(fov) + f.y * std::sin(fov)) * reach, c.y + (f.y * std::cos(fov) - f.x * std::sin(fov)) * reach);
        dl->PushClipRect(p0, p1, true);
        dl->AddTriangleFilled(c, cl, cr, IM_COL32(255, 255, 255, 45));

        // Player arrow with a dark outline so it reads on sand, grass and water
        float a = large ? 11.0f : 8.0f;
        ImVec2 tip(c.x + f.x * a, c.y + f.y * a);
        ImVec2 left(c.x - f.x * a * 0.7f + r.x * a * 0.65f, c.y - f.y * a * 0.7f + r.y * a * 0.65f);
        ImVec2 right(c.x - f.x * a * 0.7f - r.x * a * 0.65f, c.y - f.y * a * 0.7f - r.y * a * 0.65f);
        ImVec2 notch(c.x - f.x * a * 0.3f, c.y - f.y * a * 0.3f);
        dl->AddQuadFilled(tip, right, notch, left, engine_->isSwimming() ? IM_COL32(80, 200, 255, 255) : IM_COL32(255, 70, 50, 255));
        dl->AddQuad(tip, right, notch, left, IM_COL32(20, 20, 20, 220), 1.5f);
        dl->PopClipRect();

        // North marker
        ImVec2 n(p0.x + size * 0.5f, p0.y + 3.0f);
        dl->AddTriangleFilled(ImVec2(n.x, n.y), ImVec2(n.x - 5.0f, n.y + 9.0f), ImVec2(n.x + 5.0f, n.y + 9.0f),
                              IM_COL32(255, 255, 255, 220));
        dl->AddText(ImVec2(n.x - 4.0f, n.y + 10.0f), IM_COL32(255, 255, 255, 230), "N");

        // Footer: altitude above sea level + key hints
        ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y + 3.0f));
        float alt = pos.y - 1.7f - terrain.getWaterY();
        ImGui::TextColored(ImVec4(1, 1, 1, 0.85f), "%+.0f m", alt);
        ImGui::SameLine();
        const char* menuKey = engine_->pauseMenuEnabled() ? "Esc" : "Tab";
        if (large) {
            ImGui::TextDisabled(" %s: menu   M: smaller map", menuKey);
        } else {
            ImGui::TextDisabled(" %s menu  M map", menuKey);
        }
        ImGui::SameLine();
        ImGui::TextDisabled(" %.0f fps", ImGui::GetIO().Framerate);
        ImGui::End();
        ImGui::PopStyleVar(2);
    }

    // Swimming status and oxygen (only shown in the water)
    void GUI::drawHud() {
        if (!engine_->isSwimming() && engine_->getOxygen() >= 0.999f) {
            return;
        }
        ImGui::SetNextWindowPos(ImVec2(14, 14), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.45f);
        ImGui::Begin("HUD", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus);
        if (engine_->isSwimming()) {
            ImGui::PushFont(titleFont_, 20.0f);
            ImGui::TextColored(ImVec4(0.62f, 0.86f, 0.96f, 1.0f), engine_->isUnderwater() ? "Diving" : "Swimming");
            ImGui::PopFont();
            ImGui::TextDisabled("C / Ctrl dive   Space up   look down + W to dive");
        }
        float o2 = engine_->getOxygen();
        if (o2 < 0.999f || engine_->isUnderwater()) {
            ImVec4 col = o2 > 0.3f ? ImVec4(0.45f, 0.74f, 0.90f, 1.0f) : ImVec4(0.92f, 0.38f, 0.30f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, col);
            ImGui::ProgressBar(o2, ImVec2(180, 0), "Oxygen");
            ImGui::PopStyleColor();
        }
        ImGui::End();
    }

    // The engine's control panel (Tab while playing): everything that shapes the world and the picture.
    // The player's own settings are in the pause menu.
    void GUI::drawControlPanel() {
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 490.0f, 10.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(480.0f, ImGui::GetIO().DisplaySize.y - 20.0f), ImGuiCond_FirstUseEver);
        ImGui::Begin("Engine Controls   (Tab to hide)");

        // Performance
        {
            ImGuiIO& io = ImGui::GetIO();
            float fps = io.Framerate;
            float ms = fps > 0.0f ? 1000.0f / fps : 0.0f;
            ImGui::Text("FPS: %.1f (%.3f ms)", fps, ms);

            int vsMode = engine_->getVsyncEnabled() ? 1 : 0;
            int prev = vsMode;
            if (ImGui::RadioButton("VSync On", vsMode == 1)) {
                vsMode = 1;
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("VSync Off", vsMode == 0)) {
                vsMode = 0;
            }
            if (vsMode != prev) {
                engine_->vsync(vsMode == 1);
            }
        }

        drawMapPanel();
        ImGui::Separator();
        drawGraphicsPanel();
        ImGui::Separator();
        drawSkyPanel();
        ImGui::Separator();

        // Everything below shapes the island
        if (!engine_->inScene()) {
            drawTerrainPanel();
            drawFoliagePanel();
            drawVillagePanel();
        }

        ImGui::End();
    }

    void GUI::drawPauseMenu() {
        const PauseScreen screen = engine_->pauseScreen();
        if (screen == PauseScreen::None) {
            pauseShown_ = -1;
            pauseFade_ = 0.0f;
            return;
        }
        ImGuiIO& io = ImGui::GetIO();
        const float W = io.DisplaySize.x, H = io.DisplaySize.y;
        const float s = uiScale();
        const int current = engine_->currentMap();

        // --- What this screen says -------------------------------------------------------------
        // An entry opens something (Enter or a click). A setting shows its value in a second column
        // and changes with Left / Right or a click; a slider can also be dragged.
        struct Item {
            std::string label, note;
            std::function<void()> action;
            std::string value;
            std::function<void(int)> step;    // -1 / +1
            float fraction = -1.0f;           // sliders: how full the bar is, 0..1
            std::function<void(float)> drag;  // sliders: set from a position on the bar, 0..1
        };
        const char* heading = "";
        std::string title, subtitle;
        std::vector<Item> items;
        int initial = 0;
        int currentRow = -1;  // Map screen: the row of the map the player is on
        const PauseScreen cameFrom = pauseShown_ < 0 ? PauseScreen::None : (PauseScreen)pauseShown_;

        auto entry = [&](const std::string& label, std::function<void()> action, const std::string& note = {}) {
            Item it;
            it.label = label;
            it.note = note;
            it.action = std::move(action);
            items.push_back(std::move(it));
        };
        auto toggle = [&](const char* label, bool on, std::function<void(bool)> set) {
            Item it;
            it.label = label;
            it.value = on ? "On" : "Off";
            it.step = [set, on](int) { set(!on); };
            items.push_back(std::move(it));
        };
        auto choice = [&](const char* label, int index, std::vector<std::string> names, std::function<void(int)> set) {
            Item it;
            const int count = (int)names.size();
            index = std::clamp(index, 0, count - 1);
            it.label = label;
            it.value = names[index];
            it.step = [set, index, count](int d) { set((index + d + count) % count); };
            items.push_back(std::move(it));
        };
        auto slider = [&](const char* label, float v, float lo, float hi, float stepSize, const std::string& text,
                          std::function<void(float)> set) {
            Item it;
            it.label = label;
            it.value = text;
            it.fraction = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
            it.step = [=](int d) { set(std::clamp(v + d * stepSize, lo, hi)); };
            it.drag = [=](float f) { set(lo + std::clamp(f, 0.0f, 1.0f) * (hi - lo)); };
            items.push_back(std::move(it));
        };
        auto percent = [](float f) { return std::to_string((int)std::lround(f * 100.0f)) + "%"; };
        auto go = [this](PauseScreen next) { return [this, next] { engine_->setPauseScreen(next); }; };
        auto back = [this] { engine_->pauseBack(); };

        switch (screen) {
            case PauseScreen::Main:
                heading = "PAUSED";
                title = engine_->title();
                subtitle = EngineCore::mapName(current);
                entry("Resume", go(PauseScreen::None));
                entry("Settings", go(PauseScreen::Settings));
                entry("Map", go(PauseScreen::Map));
                entry("Exit to Desktop", go(PauseScreen::ConfirmExit));
                initial = cameFrom == PauseScreen::Settings      ? 1
                          : cameFrom == PauseScreen::Map         ? 2
                          : cameFrom == PauseScreen::ConfirmExit ? 3
                                                                 : 0;
                break;
            case PauseScreen::Settings:
                heading = "PAUSED";
                title = "Settings";
                subtitle = "Changes apply straight away.";
                entry("Sound", go(PauseScreen::Sound));
                entry("Graphics", go(PauseScreen::Graphics));
                entry("Change Map", go(PauseScreen::Map));
                entry("Back", back);
                initial = cameFrom == PauseScreen::Graphics ? 1 : cameFrom == PauseScreen::Map ? 2 : 0;
                break;
            case PauseScreen::Sound: {
                AudioSettings& A = engine_->audio();
                heading = "SETTINGS";
                title = "Sound";
                subtitle = "Volumes for music, effects and the world around you.";
                slider("Master Volume", A.master, 0.0f, 1.0f, 0.05f, percent(A.master), [&A](float v) { A.master = v; });
                slider("Music", A.music, 0.0f, 1.0f, 0.05f, percent(A.music), [&A](float v) { A.music = v; });
                slider("Effects", A.effects, 0.0f, 1.0f, 0.05f, percent(A.effects), [&A](float v) { A.effects = v; });
                slider("Ambience", A.ambience, 0.0f, 1.0f, 0.05f, percent(A.ambience), [&A](float v) { A.ambience = v; });
                toggle("Wind", A.wind, [&A](bool v) { A.wind = v; });
                toggle("Mute", A.muted, [&A](bool v) { A.muted = v; });
                entry("Back", back);
                break;
            }
            case PauseScreen::Graphics: {
                GraphicsSettings& G = engine_->graphics();
                heading = "SETTINGS";
                title = "Graphics";
                subtitle = engine_->gpu().renderer;
                // Picking a quality by hand keeps it: the engine stops adapting until that is turned back on
                choice("Quality", G.tier, { "Potato", "Low", "Medium", "High" }, [this](int tier) {
                    engine_->applyTier(tier, "chosen in the settings");
                    engine_->graphics().autoTier = false;
                });
                toggle("Adapt Quality Automatically", G.autoTier, [&G](bool v) { G.autoTier = v; });
                choice("Display Mode", engine_->fullscreen() ? 1 : 0, { "Windowed", "Fullscreen" },
                       [this](int mode) { engine_->requestFullscreen(mode == 1); });
                toggle("Vertical Sync", engine_->getVsyncEnabled(), [this](bool v) { engine_->vsync(v); });
                toggle("Dynamic Resolution", G.autoResolution, [&G](bool v) { G.autoResolution = v; });
                if (G.autoResolution) {
                    slider("Target Frame Rate", G.targetFps, 30.0f, 144.0f, 6.0f, std::to_string((int)std::lround(G.targetFps)) + " fps",
                           [&G](float v) { G.targetFps = std::round(v); });
                } else {
                    slider("Resolution Scale", G.renderScale, 0.4f, 1.0f, 0.05f, percent(G.renderScale),
                           [&G](float v) { G.renderScale = v; });
                }
                slider("Brightness", G.exposure, 0.5f, 1.8f, 0.05f, percent(G.exposure), [&G](float v) { G.exposure = v; });
                entry("Effects", go(PauseScreen::Effects));
                entry("Back", back);
                initial = cameFrom == PauseScreen::Effects ? (int)items.size() - 2 : 0;
                break;
            }
            case PauseScreen::Effects: {
                GraphicsSettings& G = engine_->graphics();
                FoliageParams& F = engine_->foliageParams();
                heading = "GRAPHICS";
                title = "Effects";
                subtitle = "Choosing a quality sets these to its defaults.";
                toggle("Shadows", G.shadows, [&G](bool v) { G.shadows = v; });
                toggle("Ambient Occlusion", G.ambientOcclusion, [&G](bool v) { G.ambientOcclusion = v; });
                toggle("Bloom", G.bloom, [&G](bool v) { G.bloom = v; });
                toggle("Sun Rays", G.godRays, [&G](bool v) { G.godRays = v; });
                toggle("Lens Flare", G.lensFlare, [&G](bool v) { G.lensFlare = v; });
                slider("Film Look", G.filmLook, 0.0f, 1.0f, 0.1f, G.filmLook < 0.05f ? std::string("Off") : percent(G.filmLook),
                       [&G](float v) { G.filmLook = v; });
                toggle("Film Grain", G.filmGrain > 0.0f, [&G](bool v) { G.filmGrain = v ? 0.022f : 0.0f; });
                toggle("Anti-Aliasing", G.fxaa, [&G](bool v) { G.fxaa = v; });
                toggle("Grass", F.grassEnabled, [&F](bool v) { F.grassEnabled = v; });
                entry("Back", back);
                break;
            }
            case PauseScreen::Map:
                heading = "MAP";
                title = "Choose a Map";
                subtitle = "Travelling leaves the current world behind.";
                for (size_t row = 0; row < kAllMaps.size() && (int)items.size() < kMaxMenuItems - 1; ++row) {  // menu order
                    const Map map = kAllMaps[row];
                    const int i = static_cast<int>(map);
                    if (i == current) {
                        initial = currentRow = (int)items.size();
                    }
                    entry(
                        EngineCore::mapName(i),
                        [this, i, current] {
                            if (i != current) {
                                engine_->requestMap(i);
                            }
                            engine_->setPauseScreen(PauseScreen::None);
                        },
                        i == current               ? "you are here"
                        : map == Map::OldTown      ? "desert town"
                        : map == Map::SponzaPalace ? "palace interior"
                                                   : "island");
                }
                entry("Back", back);
                break;
            case PauseScreen::ConfirmExit:
                heading = "EXIT";
                title = "Exit to Desktop?";
                subtitle = "The game will close.";
                entry("Yes, Exit", [this] { engine_->requestQuit(); });
                entry("No, Keep Playing", back);
                initial = 1;
                break;
            default: break;
        }
        const int n = std::min((int)items.size(), (int)kMaxMenuItems);
        bool hasValues = false;
        for (const Item& it : items) {
            hasValues |= (bool)it.step;
        }

        if (pauseShown_ != (int)screen) {  // a new screen: its text slides in, the selection starts over
            pauseShown_ = (int)screen;
            pauseSelected_ = initial;
            screenFade_ = 0.0f;
            std::fill(std::begin(itemGlow_), std::end(itemGlow_), 0.0f);
        }
        pauseFade_ = std::min(1.0f, pauseFade_ + io.DeltaTime * 4.0f);
        screenFade_ = std::min(1.0f, screenFade_ + io.DeltaTime * 5.0f);
        const float backdrop = easeOut(pauseFade_), in = easeOut(screenFade_);

        // --- Backdrop: the scene dimmed towards the menu's side, between letterbox bars ---------
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        const float nearSide = 0.90f * backdrop, farSide = 0.34f * backdrop;
        bg->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, H), color(kInk, nearSide), color(kInk, farSide), color(kInk, farSide),
                                    color(kInk, nearSide));
        const float bar = std::floor(H * 0.075f * backdrop);
        bg->AddRectFilled(ImVec2(0, 0), ImVec2(W, bar), IM_COL32(0, 0, 0, 255));
        bg->AddRectFilled(ImVec2(0, H - bar), ImVec2(W, H), IM_COL32(0, 0, 0, 255));

        // --- Text and rows, on a window that covers the screen -----------------------------------
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::Begin("##pause", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        // The text sits on the scene itself: a soft shadow keeps it readable over bright ground
        auto text = [&](ImFont* font, float size, ImVec2 pos, const ImVec4& col, float a, const char* begin, const char* end = nullptr) {
            const float d = std::max(1.0f, size * 0.06f);
            dl->AddText(font, size, ImVec2(pos.x + d, pos.y + d), IM_COL32(0, 0, 0, (int)(170.0f * std::clamp(a, 0.0f, 1.0f))), begin, end);
            dl->AddText(font, size, pos, color(col, a), begin, end);
        };

        // Long screens (settings, the maps) sit higher and use smaller type so they fit between the bars
        const bool dense = hasValues || n > 5;
        const float x0 = std::max(48.0f, W * 0.09f) - (1.0f - in) * 22.0f * s;
        float y = H * (dense ? 0.15f : 0.21f);
        {  // heading in spaced capitals
            float x = x0;
            const float size = 13.0f * s;
            for (const char* ch = heading; *ch; ++ch) {
                text(bodyFont_, size, ImVec2(x, y), kGold, in, ch, ch + 1);
                x += bodyFont_->CalcTextSizeA(size, FLT_MAX, 0.0f, ch, ch + 1).x + 4.0f * s;
            }
            y += 24.0f * s;
        }
        text(titleFont_, (dense ? 40.0f : 50.0f) * s, ImVec2(x0, y), kParchment, in, title.c_str());
        y += (dense ? 54.0f : 66.0f) * s;
        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + 56.0f * s * in, y + std::max(1.0f, 2.0f * s)), color(kGold, 0.9f * in));
        y += 14.0f * s;
        text(bodyFont_, 16.0f * s, ImVec2(x0, y), kMuted, in, subtitle.c_str());
        y += (dense ? 34.0f : 46.0f) * s;

        // Keyboard: Up / Down (W / S) move, Left / Right (A / D) change a setting, Enter chooses.
        // The mouse takes over when it moves.
        std::function<void()> act;
        auto choose = [&](int i) {  // Enter or a click: open an entry, flip a toggle, next choice
            if (items[i].action) {
                act = items[i].action;
            } else if (items[i].step && !items[i].drag) {
                act = [f = items[i].step] { f(+1); };
            }
        };
        if (n > 0) {
            pauseSelected_ = std::clamp(pauseSelected_, 0, n - 1);
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) || ImGui::IsKeyPressed(ImGuiKey_S)) {
                pauseSelected_ = (pauseSelected_ + 1) % n;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) || ImGui::IsKeyPressed(ImGuiKey_W)) {
                pauseSelected_ = (pauseSelected_ + n - 1) % n;
            }
            const Item& sel = items[pauseSelected_];
            if (sel.step) {
                if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_A)) {
                    act = [f = sel.step] { f(-1); };
                }
                if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_D)) {
                    act = [f = sel.step] { f(+1); };
                }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
                choose(pauseSelected_);
            }
        }
        const bool mouseMoved = io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f;

        const float size = (dense ? 21.0f : 28.0f) * s, row = (dense ? 30.0f : 46.0f) * s;
        const float valueX = x0 + 340.0f * s, barW = 170.0f * s;  // the second column, and a slider in it
        const float rowW = hasValues ? 340.0f * s + barW + 110.0f * s : 0.0f;
        for (int i = 0; i < n; ++i) {
            const Item& item = items[i];
            const ImVec2 label = titleFont_->CalcTextSizeA(size, FLT_MAX, 0.0f, item.label.c_str());
            const float top = y + i * row, cy = top + row * 0.5f;

            ImGui::SetCursorScreenPos(ImVec2(x0 - 24.0f * s, top));
            ImGui::PushID(i);
            const bool clicked = ImGui::InvisibleButton("row", ImVec2(std::max({ label.x + 150.0f * s, 340.0f * s, rowW }), row));
            if (ImGui::IsItemHovered() && mouseMoved) {
                pauseSelected_ = i;
            }
            if (item.drag && ImGui::IsItemActive() && io.MousePos.x > valueX - 12.0f * s) {
                pauseSelected_ = i;
                act = [f = item.drag, t = (io.MousePos.x - valueX) / barW] { f(t); };
            } else if (clicked) {
                pauseSelected_ = i;
                choose(i);
            }
            ImGui::PopID();

            float& glow = itemGlow_[i];
            glow += ((i == pauseSelected_ ? 1.0f : 0.0f) - glow) * std::min(1.0f, io.DeltaTime * 14.0f);
            const float x = x0 + glow * 16.0f * s;
            const ImVec4 ink = mix(kMuted, kParchment, 0.35f + 0.65f * glow);
            const float a = (0.80f + 0.20f * glow) * in;
            // A gold diamond marks the selected row
            const float cx = x - 14.0f * s, r = 4.0f * s * glow;
            if (glow > 0.02f) {
                dl->AddQuadFilled(ImVec2(cx - r, cy), ImVec2(cx, cy - r), ImVec2(cx + r, cy), ImVec2(cx, cy + r), color(kGold, glow * in));
            }
            text(titleFont_, size, ImVec2(x, cy - label.y * 0.5f), ink, a, item.label.c_str());
            if (!item.note.empty()) {
                text(bodyFont_, 13.0f * s, ImVec2(x + label.x + 14.0f * s, cy - 13.0f * s * 0.5f + 2.0f * s),
                     i == currentRow ? kGold : kMuted, (0.65f + 0.30f * glow) * in, item.note.c_str());
            }

            if (!item.step) {
                continue;
            }
            // The value column is further into the picture, where the backdrop is lighter: brighter type
            const float vs = 16.0f * s;
            const float vy = cy - vs * 0.5f - 1.0f * s;
            const ImVec4 valueInk = mix(kMuted, kParchment, 0.70f + 0.30f * glow);
            const float va = (0.90f + 0.10f * glow) * in;
            if (item.fraction >= 0.0f) {
                // Slider: a thin track, filled in gold up to the knob, with the value after it
                const float t = std::max(1.5f, 1.5f * s), knobX = valueX + barW * item.fraction;
                dl->AddRectFilled(ImVec2(valueX, cy - t), ImVec2(valueX + barW, cy + t), color(kParchment, 0.30f * in), t);
                dl->AddRectFilled(ImVec2(valueX, cy - t), ImVec2(knobX, cy + t), color(kGold, (0.75f + 0.25f * glow) * in), t);
                dl->AddCircleFilled(ImVec2(knobX, cy), (4.5f + 1.5f * glow) * s, color(mix(kGold, kParchment, glow), in));
                text(bodyFont_, vs, ImVec2(valueX + barW + 18.0f * s, vy), valueInk, va, item.value.c_str());
            } else {
                // Toggle or choice: the value between two arrows that light up with the row
                const ImVec2 vt = bodyFont_->CalcTextSizeA(vs, FLT_MAX, 0.0f, item.value.c_str());
                const bool off = item.value == "Off";
                text(bodyFont_, vs, ImVec2(valueX, vy), kGold, glow * in, "<");
                text(bodyFont_, vs, ImVec2(valueX + 20.0f * s, vy), off ? kMuted : valueInk, va, item.value.c_str());
                text(bodyFont_, vs, ImVec2(valueX + 32.0f * s + vt.x, vy), kGold, glow * in, ">");
            }
        }
        text(bodyFont_, 13.0f * s, ImVec2(x0, H - bar - 30.0f * s), kMuted, 0.85f * in,
             hasValues ? "Enter   select        Left / Right   change        Esc   back" : "Enter   select        Esc   back");

        ImGui::End();
        ImGui::PopStyleVar(2);

        // Acting on the input can change the screen (or recompile the shaders), so it waits until this one is drawn
        if (act) {
            act();
        }
    }

    void GUI::render() {
        if (!initialized_) {
            return;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // The HUD steps aside for the pause menu
        if (engine_->hudEnabled() && !engine_->paused()) {
            drawHud();
            drawMinimap();
        }
        drawPauseMenu();
        if (engine_->isGuiVisible()) {
            drawControlPanel();
        }

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }

}  // namespace isola::detail
