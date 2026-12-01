#include "openbox/actions.h"
#include "openbox/client.h"

static bool run_func_on(ObActionsData *data, gpointer options);
static bool run_func_off(ObActionsData *data, gpointer options);
static bool run_func_toggle(ObActionsData *data, gpointer options);

void action_decorations_startup(void)
{
    actions_register("Decorate", nullptr, nullptr, run_func_on);
    actions_register("Undecorate", nullptr, nullptr, run_func_off);
    actions_register("ToggleDecorations", nullptr, nullptr, run_func_toggle);
}

/* Always return FALSE because its not interactive */
static bool run_func_on(ObActionsData *data, gpointer options)
{
    if (data->client) {
        actions_client_move(data, true);
        client_set_undecorated(data->client, false);
        actions_client_move(data, false);
    }
    return false;
}

/* Always return FALSE because its not interactive */
static bool run_func_off(ObActionsData *data, gpointer options)
{
    if (data->client) {
        actions_client_move(data, true);
        client_set_undecorated(data->client, true);
        actions_client_move(data, false);
    }
    return false;
}

/* Always return FALSE because its not interactive */
static bool run_func_toggle(ObActionsData *data, gpointer options)
{
    if (data->client) {
        actions_client_move(data, true);
        client_set_undecorated(data->client, !data->client->undecorated);
        actions_client_move(data, false);
    }
    return false;
}
