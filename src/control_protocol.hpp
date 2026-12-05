#pragma once

#include "controller.hpp"

#include <map>
#include <string_view>

namespace stream {
using ControlOptions = std::map<std::string, std::string>;

ControlOptions readControlOptions(std::istream& input);
unsigned long long controlNumber(std::string_view input);
ViewSettings editControlView(ViewSettings settings, const ControlOptions& options);
void editControlNetwork(int& port, std::string& bind, const ControlOptions& options);
std::string controlStatus(const Snapshot& snapshot, std::string_view version);
std::string controlError(std::string_view message);
}
