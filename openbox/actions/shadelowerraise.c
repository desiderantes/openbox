#include "openbox/actions.h"
#include "openbox/client.h"

static bool run_func_sl(ObActionsData *data, gpointer options);
static bool run_func_ur(ObActionsData *data, gpointer options);

void action_shadelowerraise_startup()
{
    /* 3.4-compatibility */
    actions_register("ShadeLower", nullptr, nullptr, run_func_sl);
    actions_register("UnshadeRaise", nullptr, nullptr, run_func_ur);
}

/* Always return FALSE because its not interactive */
static bool run_func_sl(ObActionsData *data, gpointer options)
{
    if (data->client) {
        actions_client_move(data, true);
        if (data->client->shaded)
            stacking_lower(CLIENT_AS_WINDOW(data->client));
        else
            client_shade(data->client, true);
        actions_client_move(data, false);
    }
    return false;
}

/* Always return FALSE because its not interactive */
static bool run_func_ur(ObActionsData *data, gpointer options)
{
    if (data->client) {
        actions_client_move(data, true);
        if (data->client->shaded)
            client_shade(data->client, false);
        else
            stacking_raise(CLIENT_AS_WINDOW(data->client));
        actions_client_move(data, false);
    }
    return false;
}
