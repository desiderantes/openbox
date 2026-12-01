#include "openbox/actions.h"
#include "openbox/keyboard.h"

static bool run_func(ObActionsData *data, gpointer options);

void action_breakchroot_startup(void)
{
    actions_register("BreakChroot",
                     nullptr, nullptr,
                     run_func);
}

/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    /* break out of one chroot */
    keyboard_reset_chains(1);

    return false;
}
