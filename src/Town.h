#pragma once
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "StaticModel.h"

namespace isola::detail {

    // The old town map: a handful of building models (glTF, in assets/maps/arabian_town), each loaded
    // once and placed wherever the text file `town.layout` says, on generated ground inside a town wall.
    //
    // Every model keeps its geometry, collision BVH and baked light volume in its own space, so a
    // building that stands in the town five times is stored once. A placement is a rotation about Y
    // and a translation; drawing, shadows and the walking queries go through it.
    class Town : public StaticScene {
    public:
        ~Town() override { clear(); }
        // Free the GPU resources (call while the GL context still exists)
        void clear();
        // dir: the folder that holds town.layout and the model folders. progress(text) is called
        // before each slow step so the caller can show it.
        bool load(const std::string& dir, int maxTextureSize, float anisotropy, const std::function<void(const std::string&)>& progress);
        bool loaded() const { return !placements_.empty(); }
        void setShadowResolution(int res);
        void setAnisotropy(float amount) { textures_.setAnisotropy(amount); }

        // --- StaticScene ---
        void draw(GLuint program, const glm::mat4& view, const glm::mat4& proj, float indirect) const override;
        void buildShadow(GLuint program, const glm::vec3& sunDir) override;
        void bindShadow(GLuint program, int unit, float strength, bool enabled) const override;
        void updateIndirect(const glm::vec3&) override {}  // baked once: the volumes do not depend on the sun
        glm::vec4 lightAt(const glm::vec3& p) const override;
        float groundAt(float x, float z, float feetY) const override;
        void collide(glm::vec3& eye, float eyeHeight) const override;
        float headroom(const glm::vec3& eye) const override;
        glm::vec3 spawn() const override { return spawn_; }
        float spawnYaw() const override { return spawnYaw_; }
        glm::vec3 boundsMin() const override { return boxMin_; }
        float walkPace() const override { return 0.9f; }
        bool followsSky() const override { return true; }
        float exposureFor(float level) const override;
        int triangleCount() const override { return placedTriangles_; }
        int materialCount() const override;
        int lastDrawCalls() const override { return drawCalls_; }

        // True where the feet stand on loose ground (the streets) rather than paving or a building's floor
        bool onSand(const glm::vec3& feet) const;
        int modelCount() const { return (int)models_.size(); }
        int placementCount() const { return (int)placements_.size(); }
        int lastVisiblePlacements() const { return visible_; }
        int textureCount() const { return textures_.count(); }

    private:
        struct ModelEntry {
            std::string key, file;
            StaticModel model;
        };
        struct Placement {
            int model = 0;
            glm::mat4 toWorld{ 1.0f }, toLocal{ 1.0f };
            glm::vec3 boxMin{ 0.0f }, boxMax{ 0.0f };  // world bounds
            glm::vec3 center{ 0.0f };
            float radius = 0.0f;
        };
        struct Rect {
            float x0, z0, x1, z1;
        };
        struct Layout;

        bool readLayout(const std::string& path, Layout& layout) const;
        bool inside(const Placement& p, const glm::vec3& point, float margin) const;

        TextureStore textures_;
        std::vector<std::unique_ptr<ModelEntry>> models_;  // StaticModel is not movable (it owns a thread)
        std::vector<Placement> placements_;
        StaticModel ground_;  // streets, the paved square, the town wall and the dunes beyond it
        std::vector<Rect> paved_;
        float half_ = 47.0f;  // half the side of the square inside the wall
        glm::vec3 boxMin_{ 0.0f }, boxMax_{ 0.0f };
        glm::vec3 spawn_{ 0.0f, 1.7f, 0.0f };
        float spawnYaw_ = -90.0f;
        int placedTriangles_ = 0;
        mutable int drawCalls_ = 0, visible_ = 0;

        ShadowMap shadow_;
        std::chrono::steady_clock::time_point lastShadow_{};
    };

}  // namespace isola::detail
