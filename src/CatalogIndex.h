#pragma once
#include <QString>
namespace animationmaker {
// Product catalog indexing uses the same native NifModel as interactive loading.
// It runs only on explicit request, in a separate process, without a viewport.
int indexCatalog(const QString& root);
}
