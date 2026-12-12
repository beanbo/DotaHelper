#pragma once
#include "common.h"
namespace dh {
// A negative value means that the coin or at least one price digit was uncertain.
int ReadShopPrice(const RgbaImage& image, int x, int y, int width, int height);
}
