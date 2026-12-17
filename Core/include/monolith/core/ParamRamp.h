// MONOLITH — DSP Core
// Linear parameter smoothing. Advanced once per control sub-block or per sample.
#pragma once

namespace monolith
{

class ParamRamp
{
public:
    void reset (float value) noexcept
    {
        current = target = value;
        step = 0.0f;
        stepsLeft = 0;
    }

    // rampSteps = number of next() calls until the target is reached.
    void setTarget (float newTarget, int rampSteps) noexcept
    {
        if (! (newTarget < target) && ! (newTarget > target))   // unchanged target: keep the running ramp
            return;

        target = newTarget;

        if (rampSteps <= 0)
        {
            current = target;
            stepsLeft = 0;
            step = 0.0f;
            return;
        }

        stepsLeft = rampSteps;
        step = (target - current) / static_cast<float> (rampSteps);
    }

    float next() noexcept
    {
        if (stepsLeft > 0)
        {
            current += step;
            if (--stepsLeft == 0)
                current = target;
        }
        return current;
    }

    float value() const noexcept      { return current; }
    float targetValue() const noexcept { return target; }
    bool  isRamping() const noexcept  { return stepsLeft > 0; }

private:
    float current = 0.0f, target = 0.0f, step = 0.0f;
    int   stepsLeft = 0;
};

} // namespace monolith
