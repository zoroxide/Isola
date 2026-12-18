#include "Town.h"
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

namespace isola::detail {

    // What town.layout holds (see the comments at the top of that file)
    struct Town::Layout {
        struct Model {
            std::string key, file;
            bool vertexColors = true;
            bool volume = true;
            float cell = 0.5f;
        };
        struct Place {
            std::string key;
            float x = 0.0f, z = 0.0f, facing = 0.0f;
        };
        // A generated surface: its two textures and how many metres one repeat covers
        struct Surface {
            std::string albedo, normal;
            float tile = 3.0f;
        };
        std::vector<Model> models;
        std::vector<Place> places;
        std::vector<Rect> paved;
        Surface street, paving, wall;
        float half = 47.0f;
        float wallHeight = 5.5f;
        glm::vec3 spawn{ 0.0f, 0.0f, -90.0f };  // x, z, yaw
    };

    namespace {
        constexpr float kGroundY = -0.02f;  // just under the buildings' own floors, which sit at 0
        constexpr float kWallThickness = 1.2f;
        constexpr float kDuneReach = 320.0f;  // how far the sand goes on beyond the wall
        constexpr float kEyeHeight = 1.7f;

        float hash2(int x, int z) {
            std::uint32_t h = (std::uint32_t)x * 374761393u + (std::uint32_t)z * 668265263u;
            h = (h ^ (h >> 13)) * 1274126177u;
            return ((h ^ (h >> 16)) & 0xffff) / 65535.0f;
        }

        // Smooth noise in 0..1
        float valueNoise(float x, float z) {
            float fx = std::floor(x), fz = std::floor(z);
            int ix = (int)fx, iz = (int)fz;
            float tx = x - fx, tz = z - fz;
            tx = tx * tx * (3.0f - 2.0f * tx);
            tz = tz * tz * (3.0f - 2.0f * tz);
            float a = glm::mix(hash2(ix, iz), hash2(ix + 1, iz), tx);
            float b = glm::mix(hash2(ix, iz + 1), hash2(ix + 1, iz + 1), tx);
            return glm::mix(a, b, tz);
        }

        // Height of the sand at distance `outside` beyond the wall: flat at the wall, dunes further out
        float duneHeight(float x, float z, float outside) {
            float ramp = glm::smoothstep(2.0f, 70.0f, outside);
            float waves = 7.0f + 5.0f * std::sin(x * 0.023f + 1.7f) * std::sin(z * 0.019f + 0.4f) + 2.0f * std::sin((x + z) * 0.041f);
            return ramp * waves - 0.3f;
        }

        void setColor(ModelSource::Vertex& v, float shade) {
            // Warm, slightly uneven: dust gathers and wears off in patches
            const glm::vec3 c = glm::clamp(glm::vec3(shade, shade * 0.985f, shade * 0.96f), 0.0f, 1.0f);
            v.color[0] = (std::uint8_t)std::lround(c.r * 255.0f);
            v.color[1] = (std::uint8_t)std::lround(c.g * 255.0f);
            v.color[2] = (std::uint8_t)std::lround(c.b * 255.0f);
        }

        // A flat four-sided face. The corners are given in order around the face; normal is the side
        // it is seen from, tangent the direction in which the texture runs across it.
        void addQuad(ModelSource& out, std::vector<std::uint32_t>& indices, const glm::vec3 corners[4], const glm::vec3& normal,
                     const glm::vec3& tangent, float tile, float shade) {
            const glm::vec3 up = glm::cross(normal, tangent);  // the bitangent: towards the top of the image
            std::uint32_t base = (std::uint32_t)out.vertices.size();
            for (int i = 0; i < 4; ++i) {
                ModelSource::Vertex v;
                v.pos = corners[i];
                v.normal = normal;
                v.tangent = glm::vec4(tangent, 1.0f);
                v.uv = glm::vec2(glm::dot(corners[i], tangent), -glm::dot(corners[i], up)) / tile;
                setColor(v, shade);
                out.vertices.push_back(v);
            }
            // Counter-clockwise from the side the normal points to (the shader flips normals of back faces)
            bool ccw = glm::dot(glm::cross(corners[1] - corners[0], corners[2] - corners[0]), normal) > 0.0f;
            const int order[2][6] = { { 0, 2, 1, 0, 3, 2 }, { 0, 1, 2, 0, 2, 3 } };
            for (int k = 0; k < 6; ++k) {
                indices.push_back(base + order[ccw ? 1 : 0][k]);
            }
        }
    }

    void Town::clear() {
        for (auto& m : models_) {
            m->model.clear();
        }
        models_.clear();
        placements_.clear();
        ground_.clear();
        textures_.clear();
        shadow_.clear();
        paved_.clear();
        placedTriangles_ = 0;
    }

    void Town::setShadowResolution(int res) {
        // One map covers the whole town, so it gets twice the resolution a single building would
        shadow_.setResolution(std::min(res * 2, 4096));
    }

    int Town::materialCount() const {
        int n = ground_.materialCount();
        for (const auto& m : models_) {
            n += m->model.materialCount();
        }
        return n;
    }

    bool Town::readLayout(const std::string& path, Layout& layout) const {
        std::ifstream in(path);
        if (!in) {
            std::cerr << "Town: could not open " << path << "\n";
            return false;
        }
        std::string line;
        int number = 0;
        while (std::getline(in, line)) {
            ++number;
            if (number == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
                line.erase(0, 3);  // a byte-order mark, as some Windows editors write
            }
            size_t hash = line.find('#');
            if (hash != std::string::npos) {
                line.erase(hash);
            }
            std::istringstream s(line);
            std::string word;
            if (!(s >> word)) {
                continue;
            }
            bool ok = true;
            if (word == "size") {
                ok = static_cast<bool>(s >> layout.half);
            } else if (word == "wall") {
                ok = static_cast<bool>(s >> layout.wallHeight);
            } else if (word == "spawn") {
                ok = static_cast<bool>(s >> layout.spawn.x >> layout.spawn.y >> layout.spawn.z);
            } else if (word == "model") {
                Layout::Model m;
                ok = static_cast<bool>(s >> m.key >> m.file);
                std::string option;
                while (ok && s >> option) {
                    if (option == "nocolors") {
                        m.vertexColors = false;
                    } else if (option == "novolume") {
                        m.volume = false;
                    } else if (option.rfind("cell=", 0) == 0) {
                        m.cell = std::max(0.2f, (float)std::atof(option.c_str() + 5));
                    } else {
                        ok = false;
                    }
                }
                if (ok) {
                    layout.models.push_back(m);
                }
            } else if (word == "place") {
                Layout::Place p;
                ok = static_cast<bool>(s >> p.key >> p.x >> p.z >> p.facing);
                if (ok) {
                    layout.places.push_back(p);
                }
            } else if (word == "pave") {
                Rect r{};
                ok = static_cast<bool>(s >> r.x0 >> r.z0 >> r.x1 >> r.z1);
                if (ok) {
                    layout.paved.push_back({ std::min(r.x0, r.x1), std::min(r.z0, r.z1), std::max(r.x0, r.x1), std::max(r.z0, r.z1) });
                }
            } else if (word == "surface") {
                std::string which;
                Layout::Surface surface;
                ok = static_cast<bool>(s >> which >> surface.albedo >> surface.normal >> surface.tile) && surface.tile > 0.01f;
                if (ok && which == "street") {
                    layout.street = surface;
                } else if (ok && which == "paving") {
                    layout.paving = surface;
                } else if (ok && which == "wall") {
                    layout.wall = surface;
                } else {
                    ok = false;
                }
            } else {
                ok = false;
            }
            if (!ok) {
                std::cerr << "Town: " << path << ", line " << number << ": could not read '" << word << "'\n";
                return false;
            }
        }
        layout.half = std::round(glm::clamp(layout.half, 20.0f, 150.0f));
        return true;
    }

    namespace {
        // Streets and yards (one-metre cells, so the paved rectangles can be cut out of them), the town
        // wall, and the dunes beyond the wall that the roofs look out on. Built in world space.
        ModelSource buildGround(const std::string& dir, float half, float wallHeight, const std::vector<glm::vec4>& paved,
                                const std::string streetTex[2], float streetTile, const std::string pavingTex[2], float pavingTile,
                                const std::string wallTex[2], float wallTile) {
            ModelSource out;
            auto material = [&](const char* name, const std::string tex[2], float roughness, const glm::vec3& tint) {
                ModelSource::Material m;
                m.name = name;
                m.albedo = tex[0].empty() ? std::string() : dir + "/" + tex[0];
                m.normal = tex[1].empty() ? std::string() : dir + "/" + tex[1];
                m.metallic = 0.0f;
                m.roughness = roughness;
                m.baseColor = glm::vec4(tint, 1.0f);
                if (m.albedo.empty()) {
                    m.baseColor = glm::vec4(0.62f, 0.5f, 0.36f, 1.0f);  // plain sand colour without a texture
                }
                out.materials.push_back(m);
            };
            material("street", streetTex, 0.97f, glm::vec3(1.0f));
            material("paving", pavingTex, 0.9f, glm::vec3(0.8f, 0.86f, 0.9f));  // tiles under a film of dust
            material("wall", wallTex, 1.0f, glm::vec3(1.0f));
            std::vector<std::uint32_t> street, paving, wall;

            // --- Streets and the paved square ---
            const int n = (int)half * 2;
            auto isPaved = [&](float x, float z) {
                for (const glm::vec4& r : paved) {
                    if (x >= r.x && x <= r.z && z >= r.y && z <= r.w) {
                        return true;
                    }
                }
                return false;
            };
            // Each surface has its own vertices: the texture scale differs between them
            for (int pass = 0; pass < 2; ++pass) {
                float tile = pass ? pavingTile : streetTile;
                std::vector<std::uint32_t>& indices = pass ? paving : street;
                std::uint32_t base = (std::uint32_t)out.vertices.size();
                for (int j = 0; j <= n; ++j) {
                    for (int i = 0; i <= n; ++i) {
                        ModelSource::Vertex v;
                        float x = -half + (float)i, z = -half + (float)j;
                        v.pos = glm::vec3(x, kGroundY, z);
                        v.normal = glm::vec3(0, 1, 0);
                        v.tangent = glm::vec4(1, 0, 0, 1);
                        v.uv = glm::vec2(x, z) / tile;
                        float worn = valueNoise(x / 9.0f, z / 9.0f) * 0.7f + valueNoise(x / 2.3f + 40.0f, z / 2.3f) * 0.3f;
                        setColor(v, pass ? 0.8f + 0.2f * worn : 0.78f + 0.22f * worn);
                        out.vertices.push_back(v);
                    }
                }
                for (int j = 0; j < n; ++j) {
                    for (int i = 0; i < n; ++i) {
                        float cx = -half + (float)i + 0.5f, cz = -half + (float)j + 0.5f;
                        if (isPaved(cx, cz) != (pass == 1)) {
                            continue;
                        }
                        std::uint32_t a = base + (std::uint32_t)(j * (n + 1) + i), b = a + 1, d = a + (std::uint32_t)(n + 1), c = d + 1;
                        for (std::uint32_t k : { a, c, b, a, d, c }) {
                            indices.push_back(k);
                        }
                    }
                }
            }

            // --- Town wall: four straight runs, their ends meeting at the corners ---
            const float in = half, outer = half + kWallThickness, bottom = -0.6f, top = wallHeight;
            for (int side = 0; side < 4; ++side) {
                // Along `along`, facing the town with `inward`
                const glm::vec3 inward = side == 0   ? glm::vec3(0, 0, 1)
                                         : side == 1 ? glm::vec3(0, 0, -1)
                                         : side == 2 ? glm::vec3(1, 0, 0)
                                                     : glm::vec3(-1, 0, 0);
                const glm::vec3 along = glm::cross(glm::vec3(0, 1, 0), inward);
                const glm::vec3 a = -inward * in - along * outer, b = -inward * in + along * outer;        // inner face, at the ground
                const glm::vec3 c = -inward * outer - along * outer, d = -inward * outer + along * outer;  // outer face
                const glm::vec3 up(0.0f, top, 0.0f), down(0.0f, bottom, 0.0f);
                const glm::vec3 inner[4] = { a + down, b + down, b + up, a + up };
                addQuad(out, wall, inner, inward, along, wallTile, 0.9f);
                const glm::vec3 outside[4] = { c + down, d + down, d + up, c + up };
                addQuad(out, wall, outside, -inward, -along, wallTile, 0.9f);
                const glm::vec3 cap[4] = { a + up, b + up, d + up, c + up };
                addQuad(out, wall, cap, glm::vec3(0, 1, 0), along, wallTile, 0.8f);
            }

            // --- Dunes beyond the wall ---
            const float cell = 8.0f;
            const int dn = (int)(kDuneReach * 2.0f / cell);
            auto duneAt = [&](float x, float z) {
                float outside = std::max(std::fabs(x), std::fabs(z)) - outer;
                return duneHeight(x, z, outside);
            };
            std::uint32_t base = (std::uint32_t)out.vertices.size();
            for (int j = 0; j <= dn; ++j) {
                for (int i = 0; i <= dn; ++i) {
                    ModelSource::Vertex v;
                    float x = -kDuneReach + (float)i * cell, z = -kDuneReach + (float)j * cell;
                    v.pos = glm::vec3(x, duneAt(x, z), z);
                    const float e = 2.0f;
                    v.normal =
                        glm::normalize(glm::vec3(duneAt(x - e, z) - duneAt(x + e, z), 2.0f * e, duneAt(x, z - e) - duneAt(x, z + e)));
                    v.tangent = glm::vec4(1, 0, 0, 1);
                    v.uv = glm::vec2(x, z) / (streetTile * 2.0f);
                    setColor(v, 0.9f + 0.1f * valueNoise(x / 37.0f, z / 37.0f));
                    out.vertices.push_back(v);
                }
            }
            for (int j = 0; j < dn; ++j) {
                for (int i = 0; i < dn; ++i) {
                    float x0 = -kDuneReach + (float)i * cell, z0 = -kDuneReach + (float)j * cell;
                    // Cells wholly under the town are never seen
                    if (std::max(std::fabs(x0), std::fabs(x0 + cell)) < half && std::max(std::fabs(z0), std::fabs(z0 + cell)) < half) {
                        continue;
                    }
                    std::uint32_t a = base + (std::uint32_t)(j * (dn + 1) + i), b = a + 1, d = a + (std::uint32_t)(dn + 1), c = d + 1;
                    for (std::uint32_t k : { a, c, b, a, d, c }) {
                        street.push_back(k);
                    }
                }
            }

            const std::vector<std::uint32_t>* lists[3] = { &street, &paving, &wall };
            for (int m = 0; m < 3; ++m) {
                if (lists[m]->empty()) {
                    continue;
                }
                ModelSource::Part part;
                part.firstIndex = (std::uint32_t)out.indices.size();
                part.count = (std::uint32_t)lists[m]->size();
                part.material = m;
                out.indices.insert(out.indices.end(), lists[m]->begin(), lists[m]->end());
                out.parts.push_back(part);
            }
            return out;
        }
    }

    bool Town::load(const std::string& dir, int maxTextureSize, float anisotropy, const std::function<void(const std::string&)>& progress) {
        if (loaded()) {
            return true;
        }
        auto t0 = std::chrono::steady_clock::now();
        auto seconds = [&]() { return std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count(); };
        auto say = [&](const std::string& text) {
            if (progress) {
                progress(text);
            }
        };
        Layout layout;
        if (!readLayout(dir + "/town.layout", layout)) {
            return false;
        }
        half_ = layout.half;
        paved_ = layout.paved;

        // --- Read every model file at once (no OpenGL involved) ---
        say("Reading the buildings");
        const size_t count = layout.models.size();
        std::vector<ModelSource> sources(count);
        std::vector<std::string> errors(count);
        std::vector<char> read(count, 0);
        {
            std::vector<std::thread> readers;
            for (size_t i = 0; i < count; ++i) {
                readers.emplace_back([&, i]() {
                    read[i] = sources[i].import(dir + "/" + layout.models[i].file, layout.models[i].vertexColors, errors[i]) ? 1 : 0;
                });
            }
            for (auto& t : readers) {
                t.join();
            }
        }
        float readSecs = seconds();

        // --- All their textures in one go: most are shared between the buildings ---
        std::vector<glm::vec4> paved;
        for (const Rect& r : paved_) {
            paved.push_back(glm::vec4(r.x0, r.z0, r.x1, r.z1));
        }
        const std::string streetTex[2] = { layout.street.albedo, layout.street.normal };
        const std::string pavingTex[2] = { layout.paving.albedo, layout.paving.normal };
        const std::string wallTex[2] = { layout.wall.albedo, layout.wall.normal };
        ModelSource ground = buildGround(dir, half_, layout.wallHeight, paved, streetTex, layout.street.tile, pavingTex, layout.paving.tile,
                                         wallTex, layout.wall.tile);
        for (size_t i = 0; i < count; ++i) {
            if (read[i]) {
                StaticModel::requestTextures(sources[i], textures_);
            } else {
                std::cerr << "Town: could not load " << layout.models[i].file << ": " << errors[i] << "\n";
            }
        }
        StaticModel::requestTextures(ground, textures_);
        say("Loading " + std::to_string(textures_.count()) + " textures");
        textures_.loadPending(maxTextureSize, anisotropy, "Town");
        float textureSecs = seconds() - readSecs;

        // --- Models: GPU buffers, collision, then the light each one holds inside ---
        std::vector<int> modelOf(count, -1);
        for (size_t i = 0; i < count; ++i) {
            if (!read[i]) {
                continue;
            }
            say("Building the " + layout.models[i].key);
            auto entry = std::make_unique<ModelEntry>();
            entry->key = layout.models[i].key;
            entry->file = layout.models[i].file;
            ModelOptions options;
            options.label = "Town: " + entry->key;
            options.lightVolume = layout.models[i].volume;
            options.volumeCell = layout.models[i].cell;
            options.sunBounce = false;
            options.solidCutouts = true;
            options.findSpawn = false;
            options.plainMetals = true;
            options.stepHeight = 0.45f;  // steep mudbrick stairs
            options.bodyRadius = 0.25f;  // and doors left half open
            if (!entry->model.create(sources[i], textures_, maxTextureSize, anisotropy, options)) {
                continue;
            }
            sources[i] = ModelSource();  // the CPU copy is no longer needed
            modelOf[i] = (int)models_.size();
            models_.push_back(std::move(entry));
        }
        float buildSecs = seconds() - readSecs - textureSecs;
        say("Lighting the rooms");
        int cells = 0;
        for (auto& m : models_) {
            m->model.bakeStatic();
            cells += m->model.hasVolume() ? m->model.volumeCells() : 0;
        }
        float bakeSecs = seconds() - readSecs - textureSecs - buildSecs;

        ModelOptions groundOptions;
        groundOptions.label = "Town: ground";
        groundOptions.lightVolume = false;
        groundOptions.findSpawn = false;
        if (!ground_.create(ground, textures_, maxTextureSize, anisotropy, groundOptions)) {
            std::cerr << "Town: could not build the ground\n";
            clear();
            return false;
        }

        // --- Placements ---
        float tallest = layout.wallHeight;
        for (const Layout::Place& place : layout.places) {
            int model = -1;
            for (size_t i = 0; i < count; ++i) {
                if (layout.models[i].key == place.key) {
                    model = modelOf[i];
                }
            }
            if (model < 0) {
                std::cerr << "Town: no model '" << place.key << "' for a placement\n";
                continue;
            }
            const StaticModel& m = models_[model]->model;
            Placement p;
            p.model = model;
            p.toWorld = glm::rotate(glm::translate(glm::mat4(1.0f), glm::vec3(place.x, 0.0f, place.z)), glm::radians(place.facing),
                                    glm::vec3(0, 1, 0));
            p.toLocal = glm::inverse(p.toWorld);
            p.boxMin = glm::vec3(1e30f);
            p.boxMax = glm::vec3(-1e30f);
            glm::vec3 lo = m.boundsMin(), hi = m.boundsMax();
            for (int i = 0; i < 8; ++i) {
                glm::vec3 corner((i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z);
                glm::vec3 w = glm::vec3(p.toWorld * glm::vec4(corner, 1.0f));
                p.boxMin = glm::min(p.boxMin, w);
                p.boxMax = glm::max(p.boxMax, w);
            }
            p.center = glm::vec3(p.toWorld * glm::vec4((lo + hi) * 0.5f, 1.0f));
            p.radius = glm::length(hi - lo) * 0.5f;
            tallest = std::max(tallest, p.boxMax.y);
            placedTriangles_ += m.triangleCount();
            placements_.push_back(p);
        }
        if (placements_.empty()) {
            std::cerr << "Town: the layout places no building\n";
            clear();
            return false;
        }
        placedTriangles_ += ground_.triangleCount();
        const float reach = half_ + kWallThickness + 0.5f;
        boxMin_ = glm::vec3(-reach, -1.0f, -reach);
        boxMax_ = glm::vec3(reach, tallest + 0.5f, reach);

        // --- Where the player starts ---
        spawnYaw_ = layout.spawn.z;
        float floor = groundAt(layout.spawn.x, layout.spawn.y, 1.0f);
        spawn_ = glm::vec3(layout.spawn.x, (floor < -1e8f ? 0.0f : floor) + kEyeHeight, layout.spawn.y);

        std::cout << "Town: " << models_.size() << " models placed " << placements_.size() << " times (" << placedTriangles_
                  << " triangles), " << textures_.count() << " textures, " << cells << " light cells. Loaded in " << seconds()
                  << " s (files " << readSecs << ", textures " << textureSecs << ", models " << buildSecs << ", light " << bakeSecs
                  << ")\n";
        return true;
    }


    // ===========================================================================
    // Rendering
    // ===========================================================================
    void Town::draw(GLuint program, const glm::mat4& view, const glm::mat4& proj, float indirect) const {
        drawCalls_ = visible_ = 0;
        if (!loaded() || !program) {
            return;
        }
        glm::mat4 vp = proj * view;
        glm::vec4 planes[6];
        StaticModel::frustumPlanes(vp, planes);
        glm::vec3 eye = glm::vec3(glm::inverse(view)[3]);

        // Whole buildings outside the view are skipped; the rest go nearest first, so the ones in
        // front fill the depth buffer before those they hide are shaded
        std::vector<std::pair<float, int>> order;
        for (int i = 0; i < (int)placements_.size(); ++i) {
            const Placement& p = placements_[i];
            bool visible = true;
            for (int k = 0; k < 6; ++k) {
                if (glm::dot(glm::vec3(planes[k]), p.center) + planes[k].w < -p.radius) {
                    visible = false;
                    break;
                }
            }
            if (visible) {
                glm::vec3 nearest = glm::clamp(eye, p.boxMin, p.boxMax) - eye;
                order.push_back({ glm::dot(nearest, nearest), i });
            }
        }
        std::sort(order.begin(), order.end());
        visible_ = (int)order.size();

        StaticModel::beginDraw(program, vp, indirect);
        for (const auto& o : order) {
            const Placement& p = placements_[o.second];
            drawCalls_ += models_[p.model]->model.drawAt(program, p.toWorld, p.toLocal, planes);
        }
        drawCalls_ += ground_.drawAt(program, glm::mat4(1.0f), glm::mat4(1.0f), planes);
    }

    void Town::buildShadow(GLuint program, const glm::vec3& sunDir) {
        if (!loaded() || !program) {
            return;
        }
        glm::vec3 sun = glm::normalize(sunDir);
        if (!shadow_.needsRebuild(sun)) {
            return;
        }
        // Every building is drawn into the map: while the sun is moving (the demo's time-lapse)
        // that happens at most four times a second
        auto now = std::chrono::steady_clock::now();
        if (shadow_.built() && now - lastShadow_ < std::chrono::milliseconds(250)) {
            return;
        }
        // The town's shadows fall on the sand outside the wall too, which is past the box
        const float behind = std::min((boxMax_.y - boxMin_.y) / std::max(sun.y, 0.05f), 100.0f);
        if (!shadow_.begin(program, sun, boxMin_, boxMax_, behind)) {
            return;
        }
        for (const Placement& p : placements_) {
            models_[p.model]->model.drawDepth(program, p.toWorld);
        }
        ground_.drawDepth(program, glm::mat4(1.0f));
        shadow_.end();
        lastShadow_ = now;
    }

    void Town::bindShadow(GLuint program, int unit, float strength, bool enabled) const {
        shadow_.bind(program, unit, strength, enabled);
    }

    // ===========================================================================
    // Queries: each building answers in its own space
    // ===========================================================================
    bool Town::inside(const Placement& p, const glm::vec3& point, float margin) const {
        return point.x > p.boxMin.x - margin && point.x < p.boxMax.x + margin && point.z > p.boxMin.z - margin &&
               point.z < p.boxMax.z + margin && point.y > p.boxMin.y - margin && point.y < p.boxMax.y + margin;
    }

    glm::vec4 Town::lightAt(const glm::vec3& p) const {
        for (const Placement& place : placements_) {
            const StaticModel& m = models_[place.model]->model;
            if (m.hasVolume() && inside(place, p, 0.0f)) {
                return m.lightAt(glm::vec3(place.toLocal * glm::vec4(p, 1.0f)));
            }
        }
        return glm::vec4(1.0f, 0.1f, 0.1f, 0.1f);  // in the street: open sky and a little light off the ground
    }

    // Shaded lanes and courtyards are where most of the town is seen from, so the eye starts to open
    // well before it is dark: an alley is shown about three times brighter, a closed room fourteen.
    float Town::exposureFor(float level) const {
        return glm::clamp(std::pow(0.6f / std::max(level, 1e-4f), 0.7f), 1.0f, 14.0f);
    }

    float Town::groundAt(float x, float z, float feetY) const {
        float best = ground_.groundAt(x, z, feetY);
        glm::vec3 feet(x, feetY, z);
        for (const Placement& place : placements_) {
            if (!inside(place, feet, 2.5f)) {
                continue;
            }
            glm::vec3 local = glm::vec3(place.toLocal * glm::vec4(feet, 1.0f));
            float g = models_[place.model]->model.groundAt(local.x, local.z, local.y);
            if (g > -1e8f) {
                best = std::max(best, (place.toWorld * glm::vec4(local.x, g, local.z, 1.0f)).y);
            }
        }
        return best;
    }

    void Town::collide(glm::vec3& eye, float eyeHeight) const {
        ground_.collide(eye, eyeHeight);  // the town wall
        for (const Placement& place : placements_) {
            if (!inside(place, eye - glm::vec3(0.0f, eyeHeight * 0.5f, 0.0f), 1.5f)) {
                continue;
            }
            glm::vec3 local = glm::vec3(place.toLocal * glm::vec4(eye, 1.0f));
            models_[place.model]->model.collide(local, eyeHeight);
            eye = glm::vec3(place.toWorld * glm::vec4(local, 1.0f));
        }
    }

    float Town::headroom(const glm::vec3& eye) const {
        float room = 1e9f;
        for (const Placement& place : placements_) {
            if (inside(place, eye, 0.5f)) {
                room = std::min(room, models_[place.model]->model.headroom(glm::vec3(place.toLocal * glm::vec4(eye, 1.0f))));
            }
        }
        return room;
    }

    bool Town::onSand(const glm::vec3& feet) const {
        float street = ground_.groundAt(feet.x, feet.z, feet.y);
        if (street < -1e8f || groundAt(feet.x, feet.z, feet.y) > street + 0.01f) {
            return false;  // on a building's floor, a step or a roof
        }
        for (const Rect& r : paved_) {
            if (feet.x >= r.x0 && feet.x <= r.x1 && feet.z >= r.z0 && feet.z <= r.z1) {
                return false;
            }
        }
        return true;
    }

}  // namespace isola::detail
