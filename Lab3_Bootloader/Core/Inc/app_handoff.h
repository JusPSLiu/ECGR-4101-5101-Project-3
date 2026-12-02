#ifndef APP_HANDOFF_H
#define APP_HANDOFF_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif
bool IsApplicationValid(void);

bool JumpToApplication(void);

#ifdef __cplusplus
}
#endif

#endif 
