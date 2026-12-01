#include "openbox/actions.h"
#include "openbox/dock.h"
#include "openbox/config.h"

static bool run_func(ObActionsData *data, gpointer options);

void action_dockautohide_startup(void)
{
    actions_register("ToggleDockAutoHide",
                     nullptr, nullptr,
                     run_func);
}

/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    config_dock_hide = !config_dock_hide;
    dock_configure();

    return false;
}
