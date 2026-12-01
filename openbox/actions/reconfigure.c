#include "openbox/actions.h"
#include "openbox/openbox.h"

static bool run_func(ObActionsData *data, gpointer options);

void action_reconfigure_startup(void)
{
    actions_register("Reconfigure", nullptr, nullptr, run_func);
}

/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    ob_reconfigure();

    return false;
}
