#include "../standalone/WardrobeSavedOutfits.cpp"

namespace wardrobe {
std::filesystem::path log_file(const wchar_t*) { return {}; }
}

int main() {
    using namespace wardrobe::saved_outfits;

    requested = 2;
    constexpr u16 first_saved_id = 0x03AA;
    constexpr u16 second_saved_id = 0x2B72;
    if (configured_ids()[0] != first_saved_id || configured_ids()[1] != second_saved_id ||
        row_index(row_id(first_saved_id)) != 0 || row_index(row_id(second_saved_id)) != 1 ||
        row_index(row_id(0x2DBE)) != -1)
        return 1;

    constexpr u32 page = 42;
    OutfitRow original_row{ITEMS[0], {}};
    MapRow original_map{ITEMS[0], page};
    ListHead rows{reinterpret_cast<uintptr_t>(&original_row), 1, 1, 0};
    ListHead map{reinterpret_cast<uintptr_t>(&original_map), 1, 1, 0};
    const auto row_header = reinterpret_cast<uintptr_t>(&rows);
    const auto map_header = reinterpret_cast<uintptr_t>(&map);

    std::vector<PublishedList> pending;
    if (!stage_list<MapRow>(map_header, page, pending) ||
        !stage_list<OutfitRow>(row_header, page, pending) || pending.size() != 2)
        return 2;
    if (rows.size != 1 || map.size != 1 || !publish(pending) || rows.size != 3 || map.size != 3)
        return 3;
    const auto* row_data = reinterpret_cast<const OutfitRow*>(rows.data);
    const auto* map_data = reinterpret_cast<const MapRow*>(map.data);
    if (row_data[0].item != ITEMS[0] || row_data[1].item != row_id(first_saved_id) ||
        row_data[2].item != row_id(second_saved_id) || map_data[1].node != page || map_data[2].node != page)
        return 4;

    std::vector<PublishedList> again;
    if (!stage_list<MapRow>(map_header, page, again) ||
        !stage_list<OutfitRow>(row_header, page, again) || !again.empty())
        return 5;
    VirtualFree(reinterpret_cast<void*>(rows.data), 0, MEM_RELEASE);
    VirtualFree(reinterpret_cast<void*>(map.data), 0, MEM_RELEASE);
    return 0;
}
