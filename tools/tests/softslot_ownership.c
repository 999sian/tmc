#include "port/port_softslots.c"
#include <assert.h>
static unsigned owned[256];
unsigned int GetInventoryValue(unsigned int item) { assert(item < 256); return owned[item]; }
bool Port_Config_SoftSlotPressed(int slot) { return slot == 0; }
int main(void) {
    sLoaded = true;
    sAssignments[0] = 17; /* Previously assigned Gust Jar in another save. */
    Port_SoftSlots_Update();
    assert(!Port_SoftSlots_IsBHeld());
    assert(Port_SoftSlots_GetEffectiveBItem(1) == 1);
    assert(Port_SoftSlots_GetAssignment(0) == 0); /* L-modifier path */
    owned[17] = 1;
    Port_SoftSlots_Update();
    assert(Port_SoftSlots_IsBHeld());
    assert(Port_SoftSlots_GetEffectiveBItem(1) == 17);
    assert(Port_SoftSlots_GetAssignment(0) == 17);
    /* Ownership can change after input polling, e.g. loading another slot. */
    owned[17] = 0;
    assert(Port_SoftSlots_GetEffectiveBItem(1) == 1);
    assert(!Port_SoftSlots_IsBHeld());
    assert(sAssignments[0] == 17); /* Keep the preference for the original save. */
    sAssignments[0] = 255;
    owned[255] = 1;
    Port_SoftSlots_Update();
    assert(!Port_SoftSlots_IsBHeld());

    /* Lantern ON (16) normalizes to OFF (15) and counts as owned if either is held. */
    memset(owned, 0, sizeof(owned));
    owned[16] = 1;
    Port_SoftSlots_SetAssignment(0, 16);
    assert(sAssignments[0] == 15);
    Port_SoftSlots_Update();
    assert(Port_SoftSlots_IsBHeld());
    assert(Port_SoftSlots_GetAssignment(0) == 15);
    assert(Port_SoftSlots_HasItem(15));
    assert(Port_SoftSlots_HasItem(16));
    assert(Port_SoftSlots_GetEffectiveBItem(1) == 15);

    /* Latest sword dynamically picks highest owned sword (6 -> 4 -> 3 -> 2 -> 1). */
    memset(owned, 0, sizeof(owned));
    Port_SoftSlots_SetAssignment(0, PORT_SOFTSLOT_ITEM_LATEST_SWORD);
    Port_SoftSlots_Update();
    assert(!Port_SoftSlots_IsBHeld());
    assert(Port_SoftSlots_GetAssignment(0) == 0);
    owned[1] = 1;
    assert(Port_SoftSlots_GetAssignment(0) == 1);
    owned[2] = 1;
    assert(Port_SoftSlots_GetAssignment(0) == 2);
    owned[3] = 1;
    assert(Port_SoftSlots_GetAssignment(0) == 3);
    owned[4] = 1;
    assert(Port_SoftSlots_GetAssignment(0) == 4);
    owned[6] = 1;
    assert(Port_SoftSlots_GetAssignment(0) == 6);
    Port_SoftSlots_Update();
    assert(Port_SoftSlots_IsBHeld());
    assert(Port_SoftSlots_GetEffectiveBItem(9) == 6);
    return 0;
}
