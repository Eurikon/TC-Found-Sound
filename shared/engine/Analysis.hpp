#pragma once
#include "Audio.hpp"

namespace foundsound {
void analyse(Sample& sample, const std::function<bool()>& cancelled = {});
}
