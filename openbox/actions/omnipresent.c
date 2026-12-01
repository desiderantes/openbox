#include "openbox/actions.h"
#include "openbox/client.h"
#include "openbox/screen.h"

static bool run_func_toggle(ObActionsData *data, gpointer options);

void action_omnipresent_startup(void)
{
    actions_register("ToggleOmnipresent", nullptr, nullptr, run_func_toggle);
}

/* Always return FALSE because its not interactive */
static bool run_func_toggle(ObActionsData *data, gpointer options)
{
    if (data->client) {
        actions_client_move(data, true);
        client_set_desktop(data->client,
                           data->client->desktop == DESKTOP_ALL ?
                           screen_desktop : DESKTOP_ALL, false, true);
        actions_client_move(data, false);
    }
    return false;
}
