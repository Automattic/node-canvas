// Copyright (c) 2010 LearnBoost <tj@learnboost.com>

#pragma once

#include <napi.h>
#include <cairo.h>

class Gradient : public Napi::ObjectWrap<Gradient> {
  public:
    static void Initialize(Napi::Env& env, Napi::Object& target);
    Gradient(const Napi::CallbackInfo& info);
    void AddColorStop(const Napi::CallbackInfo& info);
    inline cairo_pattern_t *pattern(){ return _pattern; }
    inline bool isConic(){ return _isConic; }
    void setConicSource(cairo_t *ctx, double alpha, double x1, double y1, double x2, double y2);
    ~Gradient();

    Napi::Env env;

  private:
    // Conic gradients only use this to store their color stops
    cairo_pattern_t *_pattern = nullptr;
    bool _isConic = false;
    double _startAngle = 0;
    double _x = 0;
    double _y = 0;
};
