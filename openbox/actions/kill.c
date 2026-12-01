#include "openbox/actions.h"
#include "openbox/client.h"

static bool run_func(ObActionsData *data, gpointer options);

void action_kill_startup(void)
{
    actions_register("Kill",
                     nullptr, nullptr,
                     run_func);
}

/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    if (data->client)
        client_kill(data->client);

    return false;
}
