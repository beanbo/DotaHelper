#pragma once
#include "common.h"
namespace dh {
struct ShopPriceMeta {
    bool has_markup_arrow = false;
    bool has_discount_arrow = false;
};
// A negative value means that the coin or at least one price digit was uncertain.
int ReadShopPrice(const RgbaImage& image, int x, int y, int width, int height, ShopPriceMeta* outMeta = nullptr);
}
