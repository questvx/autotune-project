#pragma once

class RetuneSpeed
{
public:
    RetuneSpeed(float speed);

    float process(float targetCorrection);
    float process(float targetCorrection, float response);
    void reset() noexcept;

private:
    float speed;
    float currentCorrection;
};