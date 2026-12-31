#include "api.h"

Position adjust(Position entry) {
    ++entry.position;
    return entry;
}

int main(void) {
    if (sizeof(Position) != position_size() || alignof(Position) != position_alignment() ||
        offsetof(Position, position) != position_offset())
        return 1;
    Position out = project((Position){UINT64_MAX, 0});
    return out.id != UINT64_MAX || out.position != 1;
}
