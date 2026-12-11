// Every platform but macOS: the style's own check boxes are fine.

#include "ItemCheckStyle.h"

#include <QAbstractItemView>

void ItemCheckStyle::apply(QAbstractItemView *view)
{
    Q_UNUSED(view);
}
