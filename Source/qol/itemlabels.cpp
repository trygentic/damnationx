#include "itemlabels.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "control/control.hpp"
#include "cursor.h"
#include "engine/point.hpp"
#include "engine/render/clx_render.hpp"
#include "engine/render/primitive_render.hpp"
#include "engine/render/scrollrt.h"
#include "engine/render/ui_scale.hpp"
#include "gmenu.h"
#include "host/host_hooks.hpp"
#include "inv.h"
#include "options.h"
#include "qol/stash.h"
#include "stores.h"
#include "utils/algorithm/container.hpp"
#include "utils/format.hpp"
#include "utils/format_int.hpp"
#include "utils/language.h"

namespace devilution {

namespace {

struct ItemLabel {
	int id, width;
	Point pos;
	StringOrView text;
};

std::vector<ItemLabel> labelQueue;
struct ItemLabelHit {
	int id;
	Rectangle bounds;
	Point tile;
};
std::vector<ItemLabelHit> worldLabelHits;

bool highlightKeyPressed = false;
bool isLabelHighlighted = false;
std::array<std::optional<int>, ITEMTYPES> labelCenterOffsets;

const int BorderX = 4; // minimal horizontal space between labels
const int BorderY = 2; // minimal vertical space between labels
const int MarginX = 2; // horizontal margins between text and edges of the label

// Vertical space between the text and the edges of the label.
int TextMarginTop() { return IsSmallFontTall() ? 1 : -1; }
int TextMarginBottom() { return IsSmallFontTall() ? 1 : 3; }

// The total height of the label box.
int LabelHeight() { return (IsSmallFontTall() ? 16 : 11) + TextMarginBottom() + TextMarginTop(); }

/**
 * @brief The set of used X coordinates for a certain Y coordinate.
 */
class UsedX {
public:
	[[nodiscard]] bool contains(int val) const
	{
		return c_find(data_, val) != data_.end();
	}

	void insert(int val)
	{
		if (!contains(val))
			data_.push_back(val);
	}

	void clear()
	{
		data_.clear();
	}

private:
	std::vector<int> data_;
};

} // namespace

void ToggleItemLabelHighlight()
{
	GetOptions().Gameplay.showItemLabels.SetValue(!*GetOptions().Gameplay.showItemLabels);
}

void HighlightKeyPressed(bool pressed)
{
	highlightKeyPressed = pressed;
}

bool IsItemLabelHighlighted()
{
	return isLabelHighlighted;
}

void ResetItemlabelHighlighted()
{
	isLabelHighlighted = false;
	worldLabelHits.clear();
}

bool IsHighlightingLabelsEnabled()
{
	return !IsPlayerInStore() && highlightKeyPressed != *GetOptions().Gameplay.showItemLabels;
}

bool ShouldShowItemLabel(int id)
{
	return !IsPlayerInStore() && (IsHighlightingLabelsEnabled() || pcursitem == id);
}

void AddItemToLabelQueue(int id, Point position)
{
	if (!ShouldShowItemLabel(id))
		return;
	Item &item = Items[id];

	StringOrView textOnGround;
	if (item._itype == ItemType::Gold) {
		textOnGround = FormatRuntime(_("{:s} gold"), FormatInteger(item._ivalue));
	} else {
		textOnGround = item.getName();
	}

	int nameWidth = GetLineWidth(textOnGround);
	nameWidth += MarginX * 2;
	const int index = ItemCAnimTbl[item._iCurs];
	if (!labelCenterOffsets[index]) {
		const auto [xBegin, xEnd] = ClxMeasureSolidHorizontalBounds((*item.AnimInfo.sprites)[item.AnimInfo.currentFrame]);
		labelCenterOffsets[index].emplace((xBegin + xEnd) / 2);
	}

	position.x += *labelCenterOffsets[index];
	position.y -= TILE_HEIGHT;
	const HdWorldTransform view = GetViewTransform();
	// The labels are UI: drawn and hovered in UI space (ui_scale.hpp).
	position = ScreenToUi({ view.ToScreenX(position.x), view.ToScreenY(position.y) });
	position.x -= nameWidth / 2;
	position.y -= LabelHeight();
	labelQueue.push_back(ItemLabel { id, nameWidth, position, std::move(textOnGround) });
}

void AddItemToLabelQueueAt(int id, Point uiAnchor)
{
	if (!ShouldShowItemLabel(id))
		return;
	const Item &item = Items[id];
	StringOrView textOnGround;
	if (item._itype == ItemType::Gold) {
		textOnGround = FormatRuntime(_("{:s} gold"), FormatInteger(item._ivalue));
	} else {
		textOnGround = item.getName();
	}
	const int nameWidth = GetLineWidth(textOnGround) + MarginX * 2;
	const Point position { uiAnchor.x - nameWidth / 2, uiAnchor.y - LabelHeight() };
	labelQueue.push_back(ItemLabel { id, nameWidth, position, std::move(textOnGround) });
}

bool IsMouseOverGameArea()
{
	if ((IsRightPanelOpen()) && GetRightPanel().contains(MousePosition))
		return false;
	if ((IsLeftPanelOpen()) && GetLeftPanel().contains(MousePosition))
		return false;
	if (GetMainPanel().contains(MousePosition))
		return false;

	return true;
}

bool SelectWorldItemLabel()
{
	if (gmenu_is_active() || PauseMode != 0 || MyPlayerIsDead || IsPlayerInStore()
		    || !IsMouseOverGameArea() || LastPlayerAction != PlayerActionType::None)
		return false;
	for (const ItemLabelHit &label : worldLabelHits) {
		if (!label.bounds.contains(MousePosition) || !InDungeonBounds(label.tile)
		    || dItem[label.tile.x][label.tile.y] != label.id + 1)
			continue;
		cursPosition = label.tile;
		pcursitem = static_cast<int8_t>(label.id);
		return true;
	}
	return false;
}

void DrawItemNameLabels(const Surface &out)
{
	const Surface clippedOut = out.subregionY(0, GetUiViewportHeight());
	const bool world3d = host::DrawsWorld3D();
	worldLabelHits.clear();
	isLabelHighlighted = false;
	if (labelQueue.empty())
		return;
	UsedX usedX;
	const int labelHeight = LabelHeight();
	const int labelMarginTop = TextMarginTop();

	for (unsigned i = 0; i < labelQueue.size(); ++i) {
		usedX.clear();

		bool canShow;
		do {
			canShow = true;
			for (unsigned j = 0; j < i; ++j) {
				ItemLabel &a = labelQueue[i];
				const ItemLabel &b = labelQueue[j];
				if (std::abs(b.pos.y - a.pos.y) < labelHeight + BorderY) {
					const int widthA = a.width + BorderX + (MarginX * 2);
					const int widthB = b.width + BorderX + (MarginX * 2);
					int newpos = b.pos.x;
					if (b.pos.x >= a.pos.x && b.pos.x - a.pos.x < widthA) {
						newpos -= widthA;
						if (usedX.contains(newpos))
							newpos = b.pos.x + widthB;
					} else if (b.pos.x < a.pos.x && a.pos.x - b.pos.x < widthB) {
						newpos += widthB;
						if (usedX.contains(newpos))
							newpos = b.pos.x - widthA;
					} else
						continue;
					canShow = false;
					a.pos.x = newpos;
					usedX.insert(newpos);
				}
			}
		} while (!canShow);
	}

	for (const ItemLabel &label : labelQueue) {
		const Item &item = Items[label.id];

		if (world3d) {
			const Point start { std::max(0, label.pos.x), std::max(0, label.pos.y) };
			const Point end { std::min(clippedOut.w(), label.pos.x + label.width),
				std::min(clippedOut.h(), label.pos.y + labelHeight) };
			if (end.x > start.x && end.y > start.y)
				worldLabelHits.push_back({ label.id, { start, { end.x - start.x, end.y - start.y } }, item.position });
		} else if (MousePosition.x >= label.pos.x && MousePosition.x < label.pos.x + label.width
		    && MousePosition.y >= label.pos.y && MousePosition.y < label.pos.y + labelHeight) {
			if (!gmenu_is_active()
			    && PauseMode == 0
			    && !MyPlayerIsDead
			    && !IsPlayerInStore()
			    && IsMouseOverGameArea()
			    && LastPlayerAction == PlayerActionType::None) {
				isLabelHighlighted = true;
				cursPosition = item.position;
				pcursitem = label.id;
			}
		}
		if (pcursitem == label.id && !IsPlayerInStore())
			FillRect(clippedOut, label.pos.x, label.pos.y, label.width, labelHeight, PAL8_BLUE + 6);
		else
			DrawHalfTransparentRectTo(clippedOut, label.pos.x, label.pos.y, label.width, labelHeight);
		DrawString(clippedOut, label.text, { { label.pos.x + MarginX, label.pos.y + labelMarginTop }, { label.width, labelHeight } },
		    { .flags = item.getTextColor() });
	}
	labelQueue.clear();
}

} // namespace devilution
