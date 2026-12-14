#include "terraforming.h"
#include "sim.h"
#include "typesets.h"
namespace opsim {
TerraformingReport terraformingReport(const World& world, const WorldIndex& index, const Colony* colony) {
    TerraformingReport report;
    const Planet* planet = nullptr;
    for (auto& p : world.planets) if (p.hdr.v4 == world.game.planetId) planet = &p;
    if (!planet && world.planets.size() == 1) planet = &world.planets.front();
    if (planet) {
        report.status = planet->v16;
        report.remaining = (uint16_t)planet->v18;  // 1030:6db4: saved planet +0x18, not its initial 10000
    }
    if (colony) for (auto& ref : colony->refs0c) {
        const MapCell* cell = index.cell(ref.first);
        const Tile* tile = cell ? index.tile(cell->v16) : nullptr;
        if (tile && typeSetContains(tile->bldType, 29)) {
            if (tile->state == 5) ++report.active;
            else ++report.inactive;
        }
    }
    // 1040:2d48 divides the remaining work by operational buildings, even if
    // their Atmospheric Generation switch is off. With none, it leaves work unchanged.
    report.turns = report.active ? report.remaining / report.active : report.remaining;
    return report;
}
}
