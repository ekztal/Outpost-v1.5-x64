// opsim/research.h - the two research trees (UG-lab topics 0..111, Hot-Lab topics 114..130; 112 = None, 113 = Pause)
#pragma once
namespace opsim {
constexpr int kTechCount = 131;
struct ResearchTopic { int cost; const char* name; };   // cost = research points; every topic also needs 25 turns (ColonyTech ctor)
extern const ResearchTopic kResearchTopics[kTechCount];
extern const int kResearchParent[kTechCount];          // tree parent (-1 = root); a topic can be started once its parent is researched
// FUN_1030_23e2 picks the topic database by lab kind: UG labs use the big basic-science tree (subsystem 0x31,
// DS:0x3198, ids 0..111), Hot Labs the hazardous-research tree (subsystem 0x41, DS:0xd5e, ids 114..130).
inline bool isUGLabTopic(int t) { return t >= 0 && t < 112; }
inline bool isHotLabTopic(int t) { return t >= 114 && t < kTechCount; }
constexpr int kTopicNone = 0x70, kTopicPause = 0x71;
}
