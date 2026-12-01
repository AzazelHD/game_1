#pragma once

namespace world
{
    inline constexpr int kDefaultWorldSide = 3;

    constexpr bool isDefaultWorldNode(int id)
    {
        return id >= 0 && id < kDefaultWorldSide * kDefaultWorldSide;
    }
}
