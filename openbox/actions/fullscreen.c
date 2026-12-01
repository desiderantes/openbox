#include "openbox/actions.h"
#include "openbox/client.h"

static bool run_func_toggle(ObActionsData *data, gpointer options);

void action_fullscreen_startup(void)
{
    actions_register("ToggleFullscreen", nullptr, nullptr, run_func_toggle);
}

/* Always return FALSE because its not interactive */
static bool run_func_toggle(ObActionsData *data, gpointer options)
{
    if (data->client) {
        actions_client_move(data, true);
        client_fullscreen(data->client, !data->client->fullscreen);
        actions_client_move(data, false);
    }
    return false;
}
