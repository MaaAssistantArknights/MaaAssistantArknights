---
order: 14
icon: mdi:anvil
---

# Workshop Maintain

::: info UI-only feature
This page describes a feature implemented in the UI layer. See [Getting started](../newbie.md) for details.
:::

Workshop Maintain is a task that **automatically synthesizes materials up to a target stock**. It uses the cached depot data from [Depot Recognition](./tools.md#depot-recognition) to compute the deficit of each material, then enters the Workshop and synthesizes until the target count is reached.

Unlike [Depot Maintain](./depot-maintain.md), which farms stages to replenish materials, this task uses the Workshop to turn blue materials into purple and gold materials (and recursively tops up lower-tier ingredients).

## How it works

1. At the start, the cached depot data is used to evaluate the deficit of each plan: `deficit = target - current`. Plans that are already sufficient are logged and skipped.
2. With `Update depot data before start` checked, a depot recognition runs before synthesis so the cache matches the real stock.
3. For each plan with a deficit, the task enters the Workshop, switches to the tab of the material category (Elite materials / Skill summaries / Chips / Building materials), finds the target material and opens its recipe, sets the batch size to the deficit (max 24 per batch) and starts crafting.
4. When an ingredient is insufficient, it opens the craftable sub-material recipe, tops up the required amount using the recipe table, then returns to the current recipe.
5. Operators are selected automatically by the highest score among those with full mood; when mood is low the batch size is reduced, and the plan stops if it is still insufficient.

## Plan settings

| Setting | Description |
| :--- | :--- |
| Material | Craftable materials (with a recipe and not dual chips), sorted by rarity |
| Target count | The stock level to reach; `deficit` is computed against it |

## Presets

- `Gold materials x10`: sets every rarity-4 craftable material to 10
- `Purple materials x20`: sets every rarity-3 craftable material to 20
- `Orirock Cube x100`: sets Orirock Cube to 100

## Notes

- Place this task after the [Infrastructure shift](./infrastructure.md) task so the shift restores the Workshop operators' mood.
- Depot data is cached and may drift from reality after manual crafting or consumption; synchronize it with the `Update Data` task or the depot recognition tool, or rely on `Update depot data before start`.
- Unlike the `Missing material synthesis` tool, which requires you to open the target recipe page manually, this task runs fully automatically.
