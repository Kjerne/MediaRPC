#include "source.h"

namespace mrpc {

QList<SourceFactory>& sourceFactories() {
    static QList<SourceFactory> list;
    return list;
}

}  // namespace mrpc
