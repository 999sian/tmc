#ifndef PORT_PLAYER_CTX_H
#define PORT_PLAYER_CTX_H

/* PC current-player aliases. Keep these untyped so global.h can
 * include them before entity.h, player.h and structures.h. An existing
 * extern T gName declaration expands into the matching pointer declaration.
 * port_player_storage.h selects all six bindings together. */
#ifdef PC_PORT

#define PORT_MAX_PLAYERS 2

#define gPlayerEntity (*gPortCurPlayerEntity)
#define gPlayerState (*gPortCurPlayerState)
#define gActiveItems (*gPortCurActiveItems)
#define gPlayerClones (*gPortCurPlayerClones)
#define gPossibleInteraction (*gPortCurPossibleInteraction)
#define gCarriedEntity (*gPortCurCarriedEntity)

#endif /* PC_PORT */
#endif /* PORT_PLAYER_CTX_H */
