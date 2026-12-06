/* include/tsos/work.h : deferred work (bottom halves) executed by a kernel worker thread */
#ifndef TSOS_WORK_H
#define TSOS_WORK_H

#include <tsos/types.h>
#include <tsos/list.h>

struct work {
    struct list_node node;
    void (*fn)(struct work *w);
    bool pending;
};

void workqueue_init(void);
void work_init(struct work *w, void (*fn)(struct work *w));
bool work_schedule(struct work *w);          /* interrupt-safe; false if already pending */
uint32_t work_executed(void);                /* number of work items run so far */

#endif /* TSOS_WORK_H */
