#include "BodyLayers.h"

#include <cstdio>

int main() {
    using namespace wardrobe;
    constexpr uint8_t all = upper_detail | lower_detail | lower_hair;
    if (missing_default_layers(all, 0, false, false) != all ||
        missing_default_layers(all, 0, false, true) != upper_detail ||
        missing_default_layers(all, 0, true, false) != (lower_detail | lower_hair) ||
        missing_default_layers(all, lower_hair, false, false) != (upper_detail | lower_detail) ||
        missing_default_layers(all, all, false, false) != 0 ||
        missing_default_layers(upper_detail, 0, true, false) != 0 ||
        missing_default_layers(lower_hair, 0, false, true) != 0 ||
        !covers_region(7, BodyRegion::Upper) || !covers_region(7, BodyRegion::Lower) ||
        !covers_region(29, BodyRegion::Upper) || !covers_region(29, BodyRegion::Lower) ||
        covers_region(20, BodyRegion::Upper) || covers_region(20, BodyRegion::Lower) ||
        covers_region(10, BodyRegion::Upper) || covers_region(4, BodyRegion::Lower) ||
        item_id(body_layers[0].pair) != 0xC4A50FF5u ||
        item_id(body_layers[1].pair) != 0x5BA5864Bu ||
        item_id(body_layers[2].pair) != 0x1058A252u) {
        std::fputs("Wardrobe Freedom layer policy regression\n", stderr);
        return 1;
    }
    std::puts("Layer policy: defaults, covered regions, accessories, existing layers and item IDs passed.");
}
