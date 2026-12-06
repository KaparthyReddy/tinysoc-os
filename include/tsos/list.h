/* include/tsos/list.h : intrusive circular doubly-linked list.
 * A node that is not in any list is "self-linked" (node_init); list_del leaves it that way,
 * so list_del on an unlinked node is harmless. */
#ifndef TSOS_LIST_H
#define TSOS_LIST_H

#include <tsos/types.h>

struct list_node { struct list_node *next, *prev; };
struct list      { struct list_node head; };

static inline void node_init(struct list_node *n) { n->next = n->prev = n; }
static inline bool node_linked(const struct list_node *n) { return n->next != n; }

static inline void list_init(struct list *l) { node_init(&l->head); }
static inline bool list_empty(const struct list *l) { return l->head.next == &l->head; }

static inline void list_insert_after(struct list_node *pos, struct list_node *n)
{
    n->next = pos->next;
    n->prev = pos;
    pos->next->prev = n;
    pos->next = n;
}

static inline void list_add_head(struct list *l, struct list_node *n) { list_insert_after(&l->head, n); }
static inline void list_add_tail(struct list *l, struct list_node *n) { list_insert_after(l->head.prev, n); }

static inline void list_del(struct list_node *n)
{
    n->prev->next = n->next;
    n->next->prev = n->prev;
    node_init(n);
}

static inline struct list_node *list_first(const struct list *l)
{
    return list_empty(l) ? NULL : l->head.next;
}

static inline unsigned list_len(const struct list *l)
{
    unsigned n = 0;
    for (const struct list_node *p = l->head.next; p != &l->head; p = p->next) n++;
    return n;
}

#define list_entry(node, type, member)  container_of(node, type, member)
#define list_for_each(pos, l) \
    for ((pos) = (l)->head.next; (pos) != &(l)->head; (pos) = (pos)->next)
#define list_for_each_safe(pos, tmp, l) \
    for ((pos) = (l)->head.next, (tmp) = (pos)->next; (pos) != &(l)->head; (pos) = (tmp), (tmp) = (pos)->next)

#endif /* TSOS_LIST_H */
