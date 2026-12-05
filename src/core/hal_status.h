#ifndef BLINDSTORM_CORE_HAL_STATUS_H
#define BLINDSTORM_CORE_HAL_STATUS_H

#include <stdint.h>

namespace bs {

enum class HalStatus : uint8_t {
    OK = 0,
    TIMEOUT,
    BUS_ERR,
    DISABLED,
};

} // namespace bs

#endif // BLINDSTORM_CORE_HAL_STATUS_H
