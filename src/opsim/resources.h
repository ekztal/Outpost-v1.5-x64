// opsim/resources.h - resource index space recovered from OUTPOST.EXE (FUN_1020_c0d8)
#pragma once
namespace opsim {
constexpr int kResourceCount = 37;
enum ResourceIdx : int {
    R_Unused0 = 0,
    R_OreLifeA = 1,
    R_OreLifeB = 2,
    R_OreLifeC = 3,
    R_OreA = 4,
    R_OreB = 5,
    R_OreC = 6,
    R_OreD = 7,
    R_OreFusionA = 8,
    R_OreFusionB = 9,
    R_OreFusionC = 10,
    R_OreMinA = 11,
    R_OreMinB = 12,
    R_OreMinC = 13,
    R_LifeA = 14,
    R_LifeB = 15,
    R_LifeC = 16,
    R_MetalA = 17,
    R_MetalB = 18,
    R_MetalC = 19,
    R_MetalD = 20,
    R_PrecA = 21,
    R_PrecB = 22,
    R_MinA = 23,
    R_MinB = 24,
    R_MinC = 25,
    R_FusionA = 26,
    R_FusionB = 27,
    R_FusionC = 28,
    R_Luxury = 29,
    R_Food = 30,
    R_Sewage = 31,
    R_Unused32 = 32,
    R_MPG = 33,
    R_Unused34 = 34,
    R_Power = 35,
    R_People = 36,
};
inline const char* resourceName(int i) {
    static const char* names[kResourceCount] = {
        "Unknown", "OreLifeA", "OreLifeB", "OreLifeC", "OreA", "OreB", "OreC", "OreD", "OreFusionA", "OreFusionB", "OreFusionC", "OreMinA", "OreMinB", "OreMinC", "LifeA", "LifeB", "LifeC", "MetalA", "MetalB", "MetalC", "MetalD", "PrecA", "PrecB", "MinA", "MinB", "MinC", "FusionA", "FusionB", "FusionC", "Luxury", "Food", "Sewage", "Unknown", "MPG", "Unknown", "Power", "People"
    };
    return (i >= 0 && i < kResourceCount) ? names[i] : "Unknown";
}
} // namespace opsim
