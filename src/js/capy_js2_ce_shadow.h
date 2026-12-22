/*
 * CapyJS 2.0 (P15b-2c, Etapa 16B): window.customElements + Element.attachShadow
 * (open/closed Shadow DOM isolated on detached DOM subtrees).
 * Pure freestanding C11; zero host libc.
 */
#ifndef CAPY_JS2_CE_SHADOW_H
#define CAPY_JS2_CE_SHADOW_H

#include "capy_js2.h"

/* Install window.customElements and global customElements. */
void j2_ce_init_globals(struct j2_vm *vm);

/* Handle method calls on customElements registry or shadowRoot objects.
 * Sets `*handled = 1` when dispatched, `0` otherwise. */
struct j2_val j2_ce_shadow_call(struct j2_vm *vm, struct j2_obj *o,
                                const char *m, size_t mlen,
                                const struct j2_val *args, size_t argc,
                                int *handled);

/* Attach an open or closed shadow root to `host`. Returns the shadow root
 * object (or null when already attached / invalid host). */
struct j2_val j2_shadow_attach(struct j2_vm *vm, struct j2_obj *host,
                               const struct j2_val *args, size_t argc);

/* Project host light-DOM children matching this <slot>'s `name` attribute.
 * When `elems_only` is non-zero, only CAPY_DOM_ELEMENT children are returned. */
struct j2_val j2_slot_assigned(struct j2_vm *vm, struct j2_obj *slot_obj,
                               int elems_only);

#endif /* CAPY_JS2_CE_SHADOW_H */
