#pragma once
#include <GL/glew.h>
#include <glm/glm.hpp>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "TriangleBvh.h"

namespace isola::detail {

    // A map made of loaded models instead of generated terrain (the Sponza palace, the old town):
    // everything EngineCore asks of it while it is the current map.
    class StaticScene {
    public:
        virtual ~StaticScene() = default;

        // --- Rendering ---
        // Opaque and alpha-tested geometry. indirect: strength of the baked bounce light
        virtual void draw(GLuint program, const glm::mat4& view, const glm::mat4& proj, float indirect) const = 0;
        // Sun depth map over the scene (rebuilt only when the sun moves)
        virtual void buildShadow(GLuint program, const glm::vec3& sunDir) = 0;
        // Binds the shadow map as the "village" shadow of common.glsl (same uniforms, same filtering)
        virtual void bindShadow(GLuint program, int unit, float strength, bool enabled) const = 0;
        // Called every frame: keeps the baked light in step with the sun where the scene needs that
        virtual void updateIndirect(const glm::vec3& sunDir) = 0;
        // Baked light reaching point p, averaged over all directions: (sky visibility, bounce colour).
        // Cheap CPU lookup, used for the camera's eye adaptation.
        virtual glm::vec4 lightAt(const glm::vec3& p) const = 0;

        // --- Gameplay ---
        // Highest walkable surface under x/z that is at most a step above the feet; -1e9 when there is none
        virtual float groundAt(float x, float z, float feetY) const = 0;
        // Push the player (eye position, eyeHeight above the feet) out of walls, columns and props
        virtual void collide(glm::vec3& eye, float eyeHeight) const = 0;
        // Distance from the eye up to a ceiling (for jumps), large when there is none
        virtual float headroom(const glm::vec3& eye) const = 0;
        virtual glm::vec3 spawn() const = 0;
        virtual float spawnYaw() const = 0;
        virtual glm::vec3 boundsMin() const = 0;
        // Walking speed relative to the open island
        virtual float walkPace() const = 0;
        // True when the scene is lit by whatever sky is loaded (an outdoor place gets dark at night);
        // false when it is always shown in full daylight
        virtual bool followsSky() const = 0;
        // How far the eye opens up (1 = daylight) for the light level around the camera, where 1 is
        // the open street at noon and a closed room is a hundredth of that
        virtual float exposureFor(float level) const = 0;

        // --- Info ---
        virtual int triangleCount() const = 0;
        virtual int materialCount() const = 0;
        virtual int lastDrawCalls() const = 0;
    };

    // Material textures of one scene: decoded and block-compressed on all cores, and shared between
    // models that ship the same file (the town's buildings repeat most of their textures).
    class TextureStore {
    public:
        enum Kind { Albedo = 0, Normal = 1, MetalRough = 2 };

        ~TextureStore() { clear(); }
        // Free the GPU resources (call while the GL context still exists)
        void clear();
        // Registers a file and returns its handle; the texture exists after the next loadPending().
        // The same file asked for twice (by name, size and use) gives the same handle.
        int request(const std::string& path, Kind kind);
        // Decodes every file requested since the last call and uploads it. maxSize: larger images
        // are box-filtered down. Returns how many were loaded.
        int loadPending(int maxSize, float anisotropy, const char* label);
        // 0 when the file could not be read
        GLuint texture(int handle) const { return handle >= 0 ? entries_[handle].texture : 0; }
        // Mean colour of an albedo texture (white for a missing one)
        glm::vec3 average(int handle) const { return handle >= 0 ? entries_[handle].average : glm::vec3(1.0f); }
        void setAnisotropy(float amount);
        int count() const { return (int)entries_.size(); }

    private:
        struct Entry {
            std::string path, key;
            Kind kind = Albedo;
            GLuint texture = 0;
            glm::vec3 average{ 1.0f };
            bool pending = true;
        };
        std::vector<Entry> entries_;
    };

    // Directional depth map for the sun, fitted around a box. Bound through the "village" shadow
    // uniforms of common.glsl.
    class ShadowMap {
    public:
        ~ShadowMap() { clear(); }
        void clear();
        void setResolution(int res);
        void invalidate() { built_ = false; }
        // False when the map already shows this sun (unit vector towards the sun)
        bool needsRebuild(const glm::vec3& sun) const;
        // Starts the depth pass of everything inside the box: the program is bound with its
        // "lightViewProj" set. False when the sun is down or the map cannot be created.
        // `behind`: how far past the box, away from the sun, the map still shades what it is bound for
        // (ground that the box's shadows fall on but that casts none itself)
        bool begin(GLuint program, const glm::vec3& sun, const glm::vec3& boxMin, const glm::vec3& boxMax, float behind = 0.0f);
        bool built() const { return built_; }
        void end();
        void bind(GLuint program, int unit, float strength, bool enabled) const;

    private:
        GLuint fbo_ = 0, tex_ = 0;
        int res_ = 2048;
        glm::mat4 matrix_{ 1.0f };
        glm::vec3 sun_{ 0.0f };
        bool built_ = false;
        GLint prevFbo_ = 0, prevProgram_ = 0, prevViewport_[4] = {};
    };

    // A model before it reaches the GPU: what a glTF file contains, or geometry generated in code.
    struct ModelSource {
        struct Vertex {
            glm::vec3 pos;
            glm::vec3 normal;
            glm::vec4 tangent;  // xyz, w = bitangent sign
            glm::vec2 uv;
            std::uint8_t color[4] = { 255, 255, 255, 255 };  // multiplies the base colour
        };
        struct Material {
            std::string name;
            std::string albedo, normal, metalRough;  // texture files, empty for none
            glm::vec4 baseColor{ 1.0f };
            float metallic = 1.0f, roughness = 1.0f;
            bool mask = false;      // alpha-tested
            bool twoSided = false;  // a sheet seen from both sides (cloth, mats), not the inside of a wall
            float cutoff = 0.5f;
        };
        struct Part {
            std::uint32_t firstIndex = 0, count = 0;
            int material = 0;
        };
        std::vector<Material> materials;
        std::vector<Vertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<Part> parts;

        // Reads a glTF file with external .bin and images. Uses no OpenGL, so several files can be
        // read at once on worker threads. vertexColors: keep the file's COLOR_0 (otherwise white).
        bool import(const std::string& gltfPath, bool vertexColors, std::string& error);
    };

    struct ModelOptions {
        std::string label = "Model";  // prefix of console messages
        // Bake a light volume for the model (a grid of `volumeCell` metres over its bounds)
        bool lightVolume = true;
        float volumeCell = 0.6f;
        // The volume follows the sun (re-baked when it moves). Off for a model that is placed several
        // times at different angles: its volume then holds the sky it sees and the light that surfaces
        // open to the sky reflect, whatever the sun's direction.
        bool sunBounce = true;
        // Alpha-tested triangles (lattice screens) stop the player. Off: they are walked through, like leaves.
        bool solidCutouts = false;
        // Look for a place to stand inside the model (the palace); off for buildings of a larger scene
        bool findSpawn = true;
        // Apply the metallic factor of materials without a metal/roughness texture (brass, iron)
        bool plainMetals = false;
        // The tallest step the player walks up; lower than the floor lookup's reach (0.45 m)
        float stepHeight = 0.25f;
        // Half the width of the player's body
        float bodyRadius = 0.3f;
    };

    // One loaded model: its materials, one vertex / index buffer, a triangle BVH for walking and for
    // the light bake, and optionally a baked light volume: a 3D grid over the model stores, as L1
    // spherical harmonics, how much sky each point sees and how much sunlight bounces off the lit
    // surfaces towards it.
    //
    // Used directly it is a whole map (the Sponza palace: Crytek Sponza, glTF from the Khronos sample
    // assets in assets/maps/sponza) with its own shadow map and spawn point. A larger scene (Town)
    // owns several and draws each one wherever it is placed, through drawAt / drawDepth.
    class StaticModel : public StaticScene {
    public:
        ~StaticModel() override { clear(); }
        // Free the GPU resources (call while the GL context still exists)
        void clear();
        // Loads a glTF file as a map of its own. maxTextureSize: textures are box-filtered down to
        // this size (memory on low-end GPUs)
        bool load(const std::string& gltfPath, int maxTextureSize, float anisotropy);
        // Builds the model from a source. Textures come from `store` (shared between models), which
        // must outlive the model; files the store has not loaded yet are loaded here.
        bool create(const ModelSource& source, TextureStore& store, int maxTextureSize, float anisotropy, const ModelOptions& options);
        // Registers the source's texture files with the store, so one loadPending() can decode the
        // textures of several models together
        static void requestTextures(const ModelSource& source, TextureStore& store);
        bool loaded() const { return vao_ != 0; }

        // --- StaticScene: the model as a map of its own ---
        void draw(GLuint program, const glm::mat4& view, const glm::mat4& proj, float indirect) const override;
        void buildShadow(GLuint program, const glm::vec3& sunDir) override;
        void bindShadow(GLuint program, int unit, float strength, bool enabled) const override;
        // Start a bounce-light bake when the sun has moved, and upload a finished one.
        // The very first bake runs synchronously so the map never shows without indirect light.
        void updateIndirect(const glm::vec3& sunDir) override;
        glm::vec4 lightAt(const glm::vec3& p) const override;
        float groundAt(float x, float z, float feetY) const override;
        void collide(glm::vec3& eye, float eyeHeight) const override;
        float headroom(const glm::vec3& eye) const override;
        glm::vec3 spawn() const override { return spawn_; }
        float spawnYaw() const override { return spawnYaw_; }
        glm::vec3 boundsMin() const override { return bmin_; }
        float walkPace() const override { return 0.75f; }  // a palace, not an island: an indoor pace
        bool followsSky() const override { return false; }
        float exposureFor(float level) const override;
        int triangleCount() const override { return bvh_.triangleCount(); }
        int materialCount() const override { return (int)materials_.size(); }
        int lastDrawCalls() const override { return drawCalls_; }

        glm::vec3 boundsMax() const { return bmax_; }
        bool bakingIndirect() const { return baking_; }
        void setShadowResolution(int res) { shadow_.setResolution(res); }
        void setAnisotropy(float amount);

        // --- Pieces for a scene of several models ---
        // Uniforms shared by every model drawn with the program this frame
        static void beginDraw(GLuint program, const glm::mat4& viewProj, float indirect);
        // Frustum planes of a view-projection matrix, for drawAt
        static void frustumPlanes(const glm::mat4& viewProj, glm::vec4 planes[6]);
        // Draws the model placed by toWorld (a rotation about Y and a translation; toLocal is its
        // inverse). Parts outside the planes are skipped. Returns the number of draw calls.
        int drawAt(GLuint program, const glm::mat4& toWorld, const glm::mat4& toLocal, const glm::vec4 planes[6]) const;
        // Depth only, inside ShadowMap::begin / end
        void drawDepth(GLuint program, const glm::mat4& toWorld) const;
        // Bakes the light volume of a model without sunBounce (three passes, blocking)
        void bakeStatic();
        bool hasVolume() const { return volReady_; }
        int volumeCells() const { return volRes_.x * volRes_.y * volRes_.z; }

    private:
        struct Material {
            GLuint albedo = 0, normal = 0, metalRough = 0;
            glm::vec4 baseColor{ 1.0f };
            float metallic = 1.0f, roughness = 1.0f;
            bool mask = false, twoSided = false;
            float cutoff = 0.5f;
            glm::vec3 average{ 0.5f };  // mean albedo, for the light bake
        };
        struct Part {
            GLint firstIndex;
            GLsizei count;
            int material;
            glm::vec3 center;
            float radius;
        };

        // Light volume (CPU result of a bake): per cell L1 SH as (b.xyz, a) for sky visibility and bounce r, g, b
        struct Bake {
            glm::vec3 sun{ 0.0f };
            std::vector<glm::vec4> sky, r, g, b;
        };
        // One light bounce more than `prev` (nullptr: sky + direct sun bounce only)
        void bake(const glm::vec3& sunDir, const Bake* prev, Bake& out, int threads) const;
        glm::vec4 sample(const std::vector<glm::vec4>& vol, const glm::vec3& p) const;  // trilinear
        void uploadBake(const Bake& b);

        ModelOptions options_;
        TextureStore ownStore_;  // textures of a model loaded on its own
        TextureStore* store_ = nullptr;
        std::vector<Material> materials_;
        std::vector<Part> parts_;  // sorted: opaque materials first, then alpha-tested
        GLuint vao_ = 0, vbo_ = 0, ebo_ = 0;
        GLuint white_ = 0, flatNormal_ = 0;
        mutable int drawCalls_ = 0;

        TriangleBvh bvh_;
        glm::vec3 bmin_{ 0 }, bmax_{ 0 };
        glm::vec3 spawn_{ 0 };
        float spawnYaw_ = 180.0f;

        ShadowMap shadow_;

        // Indirect light volume
        glm::ivec3 volRes_{ 0 };
        glm::vec3 volMin_{ 0 }, volCell_{ 0.5f };
        GLuint volTex_[4] = {};
        bool volReady_ = false;
        glm::vec3 bakedSun_{ 0.0f };
        std::thread worker_;
        std::atomic<bool> baking_{ false }, bakeDone_{ false };
        std::unique_ptr<Bake> pending_;
        int settleBakes_ = 0;  // extra bakes after the sun stops (each adds a bounce)
        Bake current_;         // CPU copy of the uploaded volume (next bounce, eye adaptation)
    };

}  // namespace isola::detail
