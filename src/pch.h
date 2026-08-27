#pragma once

#include <RE/Fallout.h>
#include <F4SE/F4SE.h>

#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/spdlog.h>

using namespace std::literals;

namespace RE
{
	class NiUpdateData
	{
	public:
		float         time{ 0.0f };
		std::uint32_t flags{ 0 };
	};
}
