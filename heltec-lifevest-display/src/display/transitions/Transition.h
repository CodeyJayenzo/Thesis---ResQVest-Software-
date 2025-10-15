#ifndef TRANSITION_H
#define TRANSITION_H

#include <Arduino.h>
#include <heltec_unofficial.h>

class Transition {
public:
    virtual void start() = 0;
    virtual void update() = 0;
    virtual bool isComplete() const = 0;
    virtual ~Transition() {}
};

#endif // TRANSITION_H