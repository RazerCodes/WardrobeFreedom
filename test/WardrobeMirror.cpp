#include "../standalone/WardrobeMirror.cpp"

namespace wardrobe {
std::filesystem::path data_folder() { return {}; }
std::filesystem::path plugin_folder() { return {}; }
}

int main() {
    using namespace wardrobe;
    constexpr Id item = 0xCC198669;
    Currency wallet{cash, 65};
    Tariff original{salon_tariff, {}, {reinterpret_cast<Address>(&wallet), 1, 1, 0}, {}};
    struct PriceRecord { Id id; std::array<Id, 5> metadata; ListHeader prices; };
    static_assert(sizeof(PriceRecord) == 40);
    PriceRecord record{item, {}, {reinterpret_cast<Address>(&original), 1, 1, 0}};
    struct PriceRoot { std::array<Address, 6> metadata; ListHeader records; };
    PriceRoot root{{}, {reinterpret_cast<Address>(&record), 1, 1, 0}};
    const auto address = reinterpret_cast<Address>(&root);

    if (!ensure_mirror_tariff(address, item) || record.prices.count != 2)
        return 1;
    const auto* tariffs = reinterpret_cast<const Tariff*>(record.prices.elements);
    if (tariffs[0].kind != salon_tariff || tariffs[0].payment.elements != original.payment.elements ||
        wallet.amount != 65 || tariffs[1].kind != mirror_tariff ||
        reinterpret_cast<const Currency*>(tariffs[1].payment.elements)->amount != 0)
        return 2;
    if (!ensure_mirror_tariff(address, item) || record.prices.count != 2 ||
        ensure_mirror_tariff(address, item + 1))
        return 3;

    MirrorPurchases ledger;
    ledger.add(lucia, item);
    MirrorPurchases copy;
    copy.load(ledger.serialize());
    if (!copy.contains(lucia, item) || copy.contains(jason, item))
        return 4;
    return 0;
}
