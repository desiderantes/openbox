#include "openbox/actions.h"
#include "openbox/stacking.h"
#include "openbox/window.h"

static bool run_func(ObActionsData *data, gpointer options);

void action_raise_startup(void)
{
    actions_register("Raise", nullptr, nullptr, run_func);
}

/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    if (data->client) {
        actions_client_move(data, true);
        stacking_raise(CLIENT_AS_WINDOW(data->client));
        actions_client_move(data, false);
    }

    return false;
}
