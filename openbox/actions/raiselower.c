#include "openbox/actions.h"
#include "openbox/stacking.h"

static bool run_func(ObActionsData *data, gpointer options);

void action_raiselower_startup(void)
{
    actions_register("RaiseLower", nullptr, nullptr, run_func);
}

/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    if (data->client) {
        actions_client_move(data, true);
        stacking_restack_request(data->client, nullptr, Opposite);
        actions_client_move(data, false);
    }

    return false;
}
