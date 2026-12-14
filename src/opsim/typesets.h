// opsim/typesets.h - building type-set membership (TypeSet_Contains in the original)
#pragma once
namespace opsim {
bool typeSetContains(int typeId, int setIdx);   // setIdx 1..70, see ARCHITECTURE_NOTES
const char* typeSetLabel(int setIdx);
enum TypeSet : int { TS_Smelters=1, TS_ActiveMines=2, TS_Storage=3, TS_Warehouses=4, TS_Factories=5, TS_UGFactories=6,
    TS_Pipes=7, TS_UGPipes=8, TS_Spew=10, TS_Chapels=11, TS_PowerSourcesIncCommand=12, TS_PowerPlants=13,
    TS_UGResidences=14, TS_FoodProducers=16, TS_HotLabs=17, TS_UGLabs=18, TS_UGMines=19, TS_UGTokamaks=20,
    TS_CommTowers=21, TS_RoboCommand=30, TS_UGUniversities=22, TS_UGCommercial=23, TS_DirtFactories=24, TS_Police=25, TS_UGPolice=26, TS_UGRed=38, TS_Tokamaks=41, TS_TerrainRoadsRobotsPipes=48, TS_CommandCenters=32,
    TS_AllUnderground=40, TS_AllOperationalBuildings=43, TS_PowerSourcesIncCommand2=44, TS_CommandAndChapels=45, TS_UGCore=46, TS_TerrainAndNonTubed=47, TS_TerrainOnly=49, TS_Tier2=50, TS_Tier3=51,
    TS_RobotBuilt=60, TS_PoweredBuildings=62, TS_Roads=65, TS_Monorail=66, TS_WorkerStaffed=68, TS_TubeConnected=70 };
} // namespace opsim
