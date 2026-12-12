#pragma once
#include "common.h"

namespace dh {
bool PublicWebFile(const std::string& name);
bool ReadPublishedFile(const std::filesystem::path& root, const std::string& relative, std::vector<uint8_t>& bytes);
} // namespace dh
