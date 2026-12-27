#pragma once

#include "../../stubs/FreeRTOS.h"

#ifndef taskENTER_CRITICAL
  #define taskENTER_CRITICAL()                                                                                                              \
    do {                                                                                                                                    \
    } while (0)
#endif
#ifndef taskEXIT_CRITICAL
  #define taskEXIT_CRITICAL()                                                                                                               \
    do {                                                                                                                                    \
    } while (0)
#endif
