#pragma once

namespace solar {

struct Position {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct BlockPos {
    int x = 0;
    int y = 0;
    int z = 0;

    bool operator==(const BlockPos &other) const {
        return x == other.x && y == other.y && z == other.z;
    }

    bool operator<(const BlockPos &other) const {
        if (x != other.x) {
            return x < other.x;
        }
        if (y != other.y) {
            return y < other.y;
        }
        return z < other.z;
    }
};

}
