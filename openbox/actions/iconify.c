#include "openbox/actions.h"
#include "openbox/client.h"

static bool run_func(ObActionsData *data, gpointer options);

void action_iconify_startup(void)
{
    actions_register("Iconify",
                     nullptr, nullptr,
                     run_func);
}

/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    if (data->client) {
        actions_client_move(data, true);
        client_iconify(data->client, true, true, false);
        actions_client_move(data, false);
    }

    return false;
}
