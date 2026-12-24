/*
 * 16 save slots at the end of the external flash. The official firmware keeps
 * its projects in the same flash, so a slot that holds anything else is only
 * overwritten when the user says so. Written on request only, never by itself.
 */
#ifndef SAVES_H
#define SAVES_H

#include <stdbool.h>

#define SLOTS 16

typedef enum { SLOT_EMPTY, SLOT_USED, SLOT_FOREIGN } slot_t;
typedef enum { SAVE_IDLE, SAVE_BUSY, SAVE_DONE, SAVE_TOO_OFTEN, SAVE_FAILED } save_status_t;

bool saves_init(void);          /* looks at every slot, about 0.1 s; false without a flash chip */
slot_t saves_slot(int slot);
int saves_current(void);        /* saved or loaded last, or -1 */
int saves_newest(void);         /* saved most recently, or -1 */

bool saves_start(int slot);     /* takes what is there now; saves_run() writes it bit by bit */
save_status_t saves_run(void);  /* from the main loop; reports the end of a save once */

bool saves_load(int slot);
bool saves_undo_load(void);     /* back to what was there before the load; again to redo */

#endif
