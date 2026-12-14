// Terraforming Control's read-only fields (1010:b038, 1030:6db4, 1040:2d48).
#pragma once
#include "world.h"
namespace opsim {
struct WorldIndex;
struct TerraformingReport {
    int status = 0;
    int active = 0, inactive = 0;
    unsigned remaining = 0, turns = 0;
};
TerraformingReport terraformingReport(const World& world, const WorldIndex& index, const Colony* colony);
}
