#include "uimodule.h"

namespace mrpc {

QList<UiFactory>& uiFactories() {
    static QList<UiFactory> list;
    return list;
}

}  // namespace mrpc
