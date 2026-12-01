#include "openbox/actions.h"
#include "openbox/stacking.h"
#include "openbox/window.h"
#include "openbox/dock.h"

static bool raise_func(ObActionsData *data, gpointer options);
static bool lower_func(ObActionsData *data, gpointer options);

void action_dock_startup(void)
{
    actions_register("RaiseDock",
                     nullptr, nullptr,
                     raise_func);
    actions_register("LowerDock",
                     nullptr, nullptr,
                     lower_func);
}

/* Always return FALSE because its not interactive */
static bool raise_func(ObActionsData *data, gpointer options)
{
    actions_client_move(data, true);
    dock_raise_dock();
    actions_client_move(data, false);

    return false;
}

/* Always return FALSE because its not interactive */
static bool lower_func(ObActionsData *data, gpointer options)
{
    actions_client_move(data, true);
    dock_lower_dock();
    actions_client_move(data, false);

    return false;
}

