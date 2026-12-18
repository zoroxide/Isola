#pragma once
#include <isola/Export.hpp>

#include <array>
#include <optional>
#include <string_view>

namespace isola {

    /// The worlds the engine can show. Island maps are procedurally generated from presets
    /// (see TerrainParams). The other two are built from loaded models, on first use: Sponza Palace
    /// is the Crytek Sponza atrium (`<assets>/maps/sponza/Sponza.gltf`); Old Town is a walled desert
    /// town of mudbrick buildings whose doors, stairs and roofs can be walked
    /// (`<assets>/maps/arabian_town`).
    ///
    /// The values are stable: new maps are added at the end.
    enum class Map : int {
        BigIsland,
        Archipelago,
        Mountains,
        RollingHills,
        Plains,
        MesaCanyons,
        AlpinePeaks,
        SponzaPalace,
        OldTown,
    };

    /// Every map, in menu order (which is not the order of the values).
    inline constexpr std::array<Map, 9> kAllMaps{
        Map::OldTown, Map::BigIsland,   Map::Archipelago, Map::Mountains,    Map::RollingHills,
        Map::Plains,  Map::MesaCanyons, Map::AlpinePeaks, Map::SponzaPalace,
    };

    /// True for the procedurally generated island maps.
    constexpr bool isIsland(Map map) noexcept {
        return map != Map::SponzaPalace && map != Map::OldTown;
    }

    /// Display name, e.g. "Rolling Hills".
    ISOLA_API std::string_view toString(Map map) noexcept;

    /// Finds a map by (part of) its display name, ignoring case: "town", "sponza", "alpine", "big island".
    ISOLA_API std::optional<Map> mapFromName(std::string_view name) noexcept;

}  // namespace isola
