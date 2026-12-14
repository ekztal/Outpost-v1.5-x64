// opsim/typesets.cpp - the 70 static building type sets (TypeSets_ctor, 1008:bde0)
#include "typesets.h"
namespace opsim {
namespace {
const short* kSets[] = {
    /*  1 Smelters */ (const short[]){12, 53, 54},
    /*  2 ActiveMines */ (const short[]){51, 52},
    /*  3 Storage */ (const short[]){60, 61},
    /*  4 Warehouses */ (const short[]){58, 59},
    /*  5 Factories */ (const short[]){14, 30, 31, 32},
    /*  6 UGFactories */ (const short[]){91, 92},
    /*  7 Pipes */ (const short[]){122, 123, 124},
    /*  8 UGPipes */ (const short[]){125, 126, 127},
    /*  9 StorageOrSeed */ (const short[]){60, 61, 10},
    /* 10 Spew */ (const short[]){34, 35, 36},
    /* 11 Chapels */ (const short[]){42, 43},
    /* 12 PowerSourcesIncCommand */ (const short[]){55, 13, 18, 19, 20, 21, 110},
    /* 13 PowerPlants */ (const short[]){13, 18, 19, 20, 21, 110},
    /* 14 UGResidences */ (const short[]){79, 80, 81},
    /* 15 UGResidences2 */ (const short[]){79, 80, 81},
    /* 16 FoodProducers */ (const short[]){65, 27, 28, 29},
    /* 17 HotLabs */ (const short[]){40, 41},
    /* 18 UGLabs */ (const short[]){93, 94, 95},
    /* 19 UGMines */ (const short[]){96, 97},
    /* 20 UGTokamaks */ (const short[]){98, 99},
    /* 21 CommTowers */ (const short[]){37, 38, 39},
    /* 22 UGUniversities */ (const short[]){84, 85, 86},
    /* 23 UGCommercial */ (const short[]){87, 88, 89},
    /* 24 DirtFactories */ (const short[]){47, 48},
    /* 25 Police */ (const short[]){49, 50, 108, 109},
    /* 26 UGPolice */ (const short[]){108, 109},
    /* 27 MonoStation */ (const short[]){63},
    /* 28 UGAdmin */ (const short[]){102, 103},
    /* 29 Terraformers */ (const short[]){45, 46},
    /* 30 RoboCommand */ (const short[]){56, 57},
    /* 31 UGMedical */ (const short[]){104, 105},
    /* 32 CommandCenters */ (const short[]){11, 55},
    /* 33 UGRecreation */ (const short[]){90, 82, 83, 101},
    /* 34 MassDriver */ (const short[]){17},
    /* 35 Landers */ (const short[]){62, 65},
    /* 36 SpacePort */ (const short[]){15},
    /* 37 SeedAndLanders */ (const short[]){10, 12, 13, 14, 62, 65},
    /* 38 UGRed */ (const short[]){101},
    /* 39 AgriDomes */ (const short[]){27, 28, 29},
    /* 40 AllUnderground */ (const short[]){6, 7, 8, 9, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 112, 113, 114, 119, 120, 121, 125, 126, 127},
    /* 41 Tokamaks */ (const short[]){19, 20, 21},
    /* 42 Nano */ (const short[]){44},
    /* 43 AllOperationalBuildings */ (const short[]){11, 12, 13, 14, 15, 17, 18, 19, 20, 21, 22, 23, 24, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 53, 54, 55, 56, 57, 58, 59, 60, 61, 63, 64, 71, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 100, 101, 102, 103, 104, 105, 106, 108, 109, 110},
    /* 44 PowerSourcesIncCommand2 */ (const short[]){55, 13, 18, 19, 20, 21},
    /* 45 CommandAndChapels */ (const short[]){55, 11, 42, 43},
    /* 46 UGCore */ (const short[]){106},
    /* 47 TerrainAndNonTubed */ (const short[]){1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 18, 19, 20, 21, 37, 38, 39, 51, 52, 53, 54, 55, 62, 65, 66, 72, 73, 74, 75, 76, 77, 78, 96, 97, 98, 99, 100, 107, 110, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121},
    /* 48 TerrainRoadsRobotsPipes */ (const short[]){1, 2, 3, 4, 5, 6, 7, 8, 9, 16, 19, 20, 21, 22, 23, 24, 47, 48, 51, 52, 72, 73, 74, 76, 77, 78, 96, 97, 98, 99, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127},
    /* 49 TerrainOnly */ (const short[]){1, 2, 3, 4, 5, 6, 7, 8, 9},
    /* 50 Tier2Buildings */ (const short[]){21, 28, 31, 35, 38, 41, 43, 46, 48, 50, 52, 54, 57, 59, 61, 80, 83, 85, 88, 92, 94, 97, 99, 103, 105, 109},
    /* 51 Tier3Buildings */ (const short[]){29, 32, 36, 39, 81, 86, 89, 95},
    /* 52 NonPopulatedTypesAndCargo */ (const short[]){1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 16, 22, 23, 24, 25, 26, 33, 55, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 96, 97, 98, 99, 100, 106, 107, 110, 111, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132, 133, 134, 135, 136, 137},
    /* 53  */ (const short[]){0},
    /* 54 UGRec */ (const short[]){82, 83},
    /* 55 UGPark */ (const short[]){90},
    /* 56 SolarReceiver */ (const short[]){18},
    /* 57 SurfaceFactories */ (const short[]){30, 31, 32},
    /* 58 SurfaceSmelters */ (const short[]){53, 54},
    /* 59  */ (const short[]){0},
    /* 60 RobotBuilt */ (const short[]){22, 23, 24, 66, 71, 76, 77, 78, 107, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127, 16, 75, 62, 65, 10},
    /* 61 ResourceHandlers */ (const short[]){27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 51, 52, 53, 54, 58, 59, 60, 61, 64, 63, 91, 92},
    /* 62 PoweredBuildings */ (const short[]){15, 17, 18, 19, 20, 21, 22, 23, 24, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 63, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 91, 92, 101, 102, 103, 104, 105, 108, 109, 110},
    /* 63 PoweredBuildingsIncStorage */ (const short[]){12, 14, 15, 17, 18, 19, 20, 21, 22, 23, 24, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 64, 63, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 96, 97, 101, 102, 103, 104, 105, 108, 109, 110},
    /* 64 MonoStation2 */ (const short[]){63},
    /* 65 Roads */ (const short[]){76, 77, 78},
    /* 66 Monorail */ (const short[]){22, 23, 24},
    /* 67 IndustrialProducers */ (const short[]){12, 30, 31, 32, 51, 52, 53, 54, 91, 92},
    /* 68 WorkerStaffed */ (const short[]){20, 21, 47, 48, 49, 50, 53, 54, 56, 57, 58, 59, 60, 61, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 93, 94, 95, 101, 102, 103, 104, 105, 108, 109},
    /* 69 Dozed */ (const short[]){5, 9},
    /* 70 TubeConnected */ (const short[]){10, 11, 12, 13, 14, 15, 19, 20, 21, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 42, 43, 44, 45, 46, 47, 48, 49, 50, 55, 56, 57, 58, 59, 60, 61, 71, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 101, 102, 103, 104, 105, 106, 108, 109, 111, 122, 123, 124, 125, 126, 127},
};
const short kSetSizes[] = {3, 2, 2, 2, 4, 2, 3, 3, 3, 3, 2, 7, 6, 3, 3, 4, 2, 3, 2, 2, 3, 3, 3, 2, 4, 2, 1, 2, 2, 2, 2, 2, 4, 1, 2, 1, 6, 1, 3, 45, 3, 1, 75, 6, 4, 1, 53, 46, 9, 26, 8, 74, 0, 2, 1, 1, 3, 2, 0, 27, 22, 62, 70, 1, 3, 3, 10, 36, 2, 68};
} // namespace
bool typeSetContains(int typeId, int setIdx) {
    if (setIdx < 1 || setIdx > 70) return false;
    const short* s = kSets[setIdx - 1]; int n = kSetSizes[setIdx - 1];
    for (int i = 0; i < n; ++i) if (s[i] == typeId) return true;
    return false;
}
const char* typeSetLabel(int setIdx) {
    static const char* lbl[] = {"Smelters", "ActiveMines", "Storage", "Warehouses", "Factories", "UGFactories", "Pipes", "UGPipes", "StorageOrSeed", "Spew", "Chapels", "PowerSourcesIncCommand", "PowerPlants", "UGResidences", "UGResidences2", "FoodProducers", "HotLabs", "UGLabs", "UGMines", "UGTokamaks", "CommTowers", "UGUniversities", "UGCommercial", "DirtFactories", "Police", "UGPolice", "MonoStation", "UGAdmin", "Terraformers", "RoboCommand", "UGMedical", "CommandCenters", "UGRecreation", "MassDriver", "Landers", "SpacePort", "SeedAndLanders", "UGRed", "AgriDomes", "AllUnderground", "Tokamaks", "Nano", "AllOperationalBuildings", "PowerSourcesIncCommand2", "CommandAndChapels", "UGCore", "TerrainAndNonTubed", "TerrainRoadsRobotsPipes", "TerrainOnly", "Tier2Buildings", "Tier3Buildings", "NonPopulatedTypesAndCargo", "", "UGRec", "UGPark", "SolarReceiver", "SurfaceFactories", "SurfaceSmelters", "", "RobotBuilt", "ResourceHandlers", "PoweredBuildings", "PoweredBuildingsIncStorage", "MonoStation2", "Roads", "Monorail", "IndustrialProducers", "WorkerStaffed", "Dozed", "TubeConnected"};
    return (setIdx >= 1 && setIdx <= 70) ? lbl[setIdx - 1] : "";
}
} // namespace opsim
