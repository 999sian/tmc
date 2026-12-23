#ifndef PORT_PLAYER_STORAGE_H
#define PORT_PLAYER_STORAGE_H

#include "player.h"

#ifdef PC_PORT
/* Fixed backing storage for the lvalues in port_player_ctx.h. Tables
 * such as the memory viewer and save-state regions need stable addresses
 * even when a handler temporarily selects another player. */
extern PlayerEntity gPortPlayerEntities[PORT_MAX_PLAYERS];
extern PlayerState gPortPlayerStates[PORT_MAX_PLAYERS];
extern Entity* gPortPlayerClones[PORT_MAX_PLAYERS][3];
extern ItemBehavior gPortActiveItems[PORT_MAX_PLAYERS][MAX_ACTIVE_ITEMS];
extern PossibleInteraction gPortPossibleInteractions[PORT_MAX_PLAYERS];
extern CarriedEntity gPortCarriedEntities[PORT_MAX_PLAYERS];

/* Complete the unsized array declaration from player.h. */
extern Entity* (*gPortCurPlayerClones)[3];

static inline int Port_PlayerContextIndex(void) {
    return gPortCurPlayerEntity == &gPortPlayerEntities[1];
}

/* Return the previous index for a matching restore. An invalid index
 * leaves every binding intact and returns -1. This only redirects player
 * storage. Input, HUD, health and other shared state belong to the caller. */
static inline int Port_SelectPlayerContext(unsigned index) {
    if (index >= PORT_MAX_PLAYERS)
        return -1;
    const int previous = Port_PlayerContextIndex();
    gPortCurPlayerEntity = &gPortPlayerEntities[index];
    gPortCurPlayerState = &gPortPlayerStates[index];
    gPortCurPlayerClones = &gPortPlayerClones[index];
    gPortCurActiveItems = &gPortActiveItems[index];
    gPortCurPossibleInteraction = &gPortPossibleInteractions[index];
    gPortCurCarriedEntity = &gPortCarriedEntities[index];
    return previous;
}
#endif
#endif
