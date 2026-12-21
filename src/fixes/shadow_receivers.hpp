// The US level display lists mix solid geometry and fences. The shadow pass replaces the
// surface texture with the silhouette, making the gaps between posts receive shadow too.
#pragma once

#include <cstdint>

namespace conker::shadow {

// Bank 04, segment 0. func_15001460 numbers triangles in display-list order, including
// both windings of a two-sided panel. These are the runs using open fencing and upright
// grilles. Keep the scene's triangle count as a check against a different layout.
// Do not filter a texture everywhere: e.g. 4160 also draws horizontal grates.
struct Fence {
    int scene;
    int triangles;
    int first;
    int count;
    int texture;
};

inline constexpr Fence fences[] = {
    { 0, 1323,  824,  4, 4160},  // Bull field grille
    { 1, 1538, 1500, 12, 4160},  // Barn grille
    { 6, 4154, 3170, 64, 1831},  // Windy railings
    {12, 2959, 1940, 36,  286},  // Farmyard fences
    {28, 2715, 1938,  4, 2735},  // Canyon lattice
    {41, 2293, 1101, 52, 2247},  // Hungover fence
    {44, 3136, 1057, 10, 4160},  // Poo Cabin grilles
    {55, 2540,   92, 16, 2248},  // The Bluff fence
    {59, 4381, 2975, 32, 1831},  // Windy after the explosion
    {60, 5530, 5482, 36,  279},  // Batula's ironwork
    {65, 2724, 1399,  2, 4160},  // Graveyard grille
    {65, 2724, 2305, 32, 2851},  // Graveyard fence
};

inline bool known_layout(int scene, int triangles) {
    for (const Fence& fence : fences) {
        if (fence.scene == scene && fence.triangles == triangles) return true;
    }
    return false;
}

// Only consider faces the game selected for this particular shadow. Keeping a
// face also registers it for masking after the game clips the projection.
template <class Keep>
void filter_fences(int scene, int triangles, int32_t* receivers, Keep keep) {
    for (const Fence& fence : fences) {
        if (scene != fence.scene || triangles != fence.triangles) {
            continue;
        }
        for (int i = fence.first; i < fence.first + fence.count; ++i) {
            const uint32_t bit = 1u << (i % 32);
            if ((receivers[i / 32] & bit) && !keep(i, fence.texture)) receivers[i / 32] &= ~bit;
        }
    }
}

inline void filter_fences(int scene, int triangles, int32_t* receivers) {
    filter_fences(scene, triangles, receivers, [](int, int) { return false; });
}

// func_150039E0 stores 0x8000 | segment at prop +0x54 for scene models. Shared
// models have the high bit clear. func_15003668 stores the triangle count at
// +0x56. Only handle props made entirely of fence panels.
struct FenceProp {
    int scene;
    int segment;
    int triangles;
    int texture;
};

inline constexpr FenceProp fence_props[] = {
    { 6, 24,  5, 2248},  // Windy fence
    {12, 13,  4,  286},  // Farmyard gate
    {12, 27, 10, 4160},  // Farmyard grilles
    {12, 28, 10, 4160},
    {12, 30,  4, 4160},
    {41, 19,  4, 4160},  // Hungover grille
    {41, 22,  4,  272},  // Hungover gate
    {55,  8,  5, 4160},  // The Bluff grille
    {59, 25,  5, 2248},  // Windy fence after the explosion
};

inline const FenceProp* fence_prop(int scene, uint16_t model, uint16_t triangles) {
    for (const FenceProp& prop : fence_props) {
        if (scene == prop.scene && model == (0x8000 | prop.segment) && triangles == prop.triangles) {
            return &prop;
        }
    }
    return nullptr;
}

}  // namespace conker::shadow
