#pragma once
#include "InfrastProductionTask.h"

namespace asst
{
// 回收站换班：清空后按位置补满进驻位，跳过在其他生产设施工作与心情不足的干员（本设施现任心情达标时可连任）；
// 不做技能挑选（当前仅旅骨拥有回收站技能，按评分挑选意义有限）。
class InfrastRecycleTask final : public InfrastProductionTask
{
public:
    using InfrastProductionTask::InfrastProductionTask;
    virtual ~InfrastRecycleTask() override = default;

    virtual size_t max_num_of_opers() const noexcept override { return 2ULL; }

protected:
    virtual bool _run() override;

private:
    bool fill_slots();
};
}
