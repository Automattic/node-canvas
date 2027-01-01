// Copyright (c) 2010 LearnBoost <tj@learnboost.com>

#include "CanvasGradient.h"
#include "InstanceData.h"

#include "Canvas.h"
#include "color.h"

#include <algorithm>
#include <cmath>
#include <vector>

/*
 * Initialize CanvasGradient.
 */

void
Gradient::Initialize(Napi::Env& env, Napi::Object& exports) {
  InstanceData* data = env.GetInstanceData<InstanceData>();

  Napi::Function ctor = DefineClass(env, "CanvasGradient", {
    InstanceMethod<&Gradient::AddColorStop>("addColorStop", napi_default_method)
  });

  exports.Set("CanvasGradient", ctor);
  data->CanvasGradientCtor = Napi::Persistent(ctor);
}

/*
 * Initialize a new CanvasGradient.
 */

Gradient::Gradient(const Napi::CallbackInfo& info) : Napi::ObjectWrap<Gradient>(info), env(info.Env()) {
  InstanceData* data = env.GetInstanceData<InstanceData>();
  info.This().As<Napi::Object>().TypeTag(&data->tags.Gradient);
  // Linear
  if (
    4 == info.Length() &&
    info[0].IsNumber() &&
    info[1].IsNumber() &&
    info[2].IsNumber() &&
    info[3].IsNumber()
  ) {
    double x0 = info[0].As<Napi::Number>().DoubleValue();
    double y0 = info[1].As<Napi::Number>().DoubleValue();
    double x1 = info[2].As<Napi::Number>().DoubleValue();
    double y1 = info[3].As<Napi::Number>().DoubleValue();
    _pattern = cairo_pattern_create_linear(x0, y0, x1, y1);
    return;
  }

  // Radial
  if (
    6 == info.Length() &&
    info[0].IsNumber() &&
    info[1].IsNumber() &&
    info[2].IsNumber() &&
    info[3].IsNumber() &&
    info[4].IsNumber() &&
    info[5].IsNumber()
  ) {
    double x0 = info[0].As<Napi::Number>().DoubleValue();
    double y0 = info[1].As<Napi::Number>().DoubleValue();
    double r0 = info[2].As<Napi::Number>().DoubleValue();
    double x1 = info[3].As<Napi::Number>().DoubleValue();
    double y1 = info[4].As<Napi::Number>().DoubleValue();
    double r1 = info[5].As<Napi::Number>().DoubleValue();
    _pattern = cairo_pattern_create_radial(x0, y0, r0, x1, y1, r1);
    return;
  }

  // Conic
  if (
    3 == info.Length() &&
    info[0].IsNumber() &&
    info[1].IsNumber() &&
    info[2].IsNumber()
  ) {
    double startAngle = info[0].As<Napi::Number>().DoubleValue();
    double x = info[1].As<Napi::Number>().DoubleValue();
    double y = info[2].As<Napi::Number>().DoubleValue();
    if (std::isfinite(startAngle) && std::isfinite(x) && std::isfinite(y)) {
      _isConic = true;
      _startAngle = std::fmod(startAngle, 2 * M_PI);
      _x = x;
      _y = y;
      _pattern = cairo_pattern_create_linear(0, 0, 1, 0);
      return;
    }
  }

  Napi::TypeError::New(env, "invalid arguments").ThrowAsJavaScriptException();
}

/*
 * Cairo has no conic gradients, so color every pixel of an image by its angle
 * and use that as the source. The image only covers the given area (in user
 * space), which has to include everything that is about to be drawn.
 */

void
Gradient::setConicSource(cairo_t *ctx, double alpha, double x1, double y1, double x2, double y2) {
  struct Stop { double offset; rgba_t color; };
  int count = 0;
  cairo_pattern_get_color_stop_count(_pattern, &count);
  std::vector<Stop> stops(count);
  for (int i = 0; i < count; i++) {
    rgba_t& color = stops[i].color;
    cairo_pattern_get_color_stop_rgba(_pattern, i, &stops[i].offset, &color.r, &color.g, &color.b, &color.a);
  }

  cairo_matrix_t matrix;
  cairo_get_matrix(ctx, &matrix);
  cairo_matrix_t inverse = matrix;
  bool invertible = cairo_matrix_invert(&inverse) == CAIRO_STATUS_SUCCESS;

  // Find the pixels to color: the area, plus room for antialiasing, in the clip
  double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
  for (int i = 0; i < 4; i++) {
    double x = i & 1 ? x2 : x1;
    double y = i & 2 ? y2 : y1;
    cairo_matrix_transform_point(&matrix, &x, &y);
    if (!std::isfinite(x) || !std::isfinite(y)) {
      // An infinite miter limit, for example. Use the whole clip.
      left = top = -INFINITY;
      right = bottom = INFINITY;
      break;
    }
    left = std::min(left, x);
    top = std::min(top, y);
    right = std::max(right, x);
    bottom = std::max(bottom, y);
  }
  cairo_identity_matrix(ctx);
  double clipLeft, clipTop, clipRight, clipBottom;
  cairo_clip_extents(ctx, &clipLeft, &clipTop, &clipRight, &clipBottom);
  left = std::floor(std::max(clipLeft, left - 2));
  top = std::floor(std::max(clipTop, top - 2));
  right = std::ceil(std::min(clipRight, right + 2));
  bottom = std::ceil(std::min(clipBottom, bottom + 2));

  // No stops means transparent black
  if (count == 0 || !invertible || !(left < right) || !(top < bottom)) {
    cairo_set_source_rgba(ctx, 0, 0, 0, 0);
    cairo_set_matrix(ctx, &matrix);
    return;
  }

  // PDFs and SVGs can be zoomed in on, so give them a sharper image, within
  // cairo's size limit and about 8 million pixels (a full A4 page)
  constexpr int maxSize = 32767;
  constexpr double maxPixels = 1 << 23;
  double scale = 1;
  if (cairo_surface_get_type(cairo_get_target(ctx)) != CAIRO_SURFACE_TYPE_IMAGE) {
    scale = std::min({
      4.,
      maxSize / std::max(right - left, bottom - top),
      std::sqrt(maxPixels / ((right - left) * (bottom - top)))
    });
  }
  int width = std::min(maxSize, static_cast<int>(std::ceil((right - left) * scale)));
  int height = std::min(maxSize, static_cast<int>(std::ceil((bottom - top) * scale)));
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
  if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(surface);
    cairo_set_source_rgba(ctx, 0, 0, 0, 0);
    cairo_set_matrix(ctx, &matrix);
    Napi::Error::New(env, "Failed to allocate conic gradient").ThrowAsJavaScriptException();
    return;
  }

  unsigned char *data = cairo_image_surface_get_data(surface);
  int stride = cairo_image_surface_get_stride(surface);
  for (int row = 0; row < height; row++) {
    uint32_t *pixels = reinterpret_cast<uint32_t *>(data + static_cast<size_t>(row) * stride);
    for (int col = 0; col < width; col++) {
      double x = left + (col + 0.5) / scale;
      double y = top + (row + 0.5) / scale;
      cairo_matrix_transform_point(&inverse, &x, &y);
      double offset = (std::atan2(y - _y, x - _x) - _startAngle) / (2 * M_PI);
      offset -= std::floor(offset);

      // The first stop after this offset. With repeated stops, the last one wins.
      auto next = std::upper_bound(stops.begin(), stops.end(), offset,
        [](double value, const Stop& stop) { return value < stop.offset; });
      const Stop& s1 = next == stops.end() ? stops.back() : *next;
      const Stop& s0 = next == stops.begin() ? s1 : *(next - 1);
      double t = s1.offset > s0.offset ? (offset - s0.offset) / (s1.offset - s0.offset) : 0;

      double a = (s0.color.a + (s1.color.a - s0.color.a) * t) * alpha * 255;
      uint32_t r = static_cast<uint32_t>((s0.color.r + (s1.color.r - s0.color.r) * t) * a + 0.5);
      uint32_t g = static_cast<uint32_t>((s0.color.g + (s1.color.g - s0.color.g) * t) * a + 0.5);
      uint32_t b = static_cast<uint32_t>((s0.color.b + (s1.color.b - s0.color.b) * t) * a + 0.5);
      pixels[col] = static_cast<uint32_t>(a + 0.5) << 24 | r << 16 | g << 8 | b;
    }
  }
  cairo_surface_mark_dirty(surface);

  cairo_pattern_t *image = cairo_pattern_create_for_surface(surface);
  cairo_surface_destroy(surface);
  cairo_matrix_t imageMatrix;
  cairo_matrix_init(&imageMatrix, scale, 0, 0, scale, -left * scale, -top * scale);
  cairo_pattern_set_matrix(image, &imageMatrix);
  cairo_pattern_set_filter(image, CAIRO_FILTER_NEAREST);
  cairo_set_source(ctx, image);
  cairo_pattern_destroy(image);
  cairo_set_matrix(ctx, &matrix);
}

/*
 * Add color stop.
 */

void
Gradient::AddColorStop(const Napi::CallbackInfo& info) {
  if (!info[0].IsNumber()) {
    Napi::TypeError::New(env, "offset required").ThrowAsJavaScriptException();
    return;
  }

  if (!info[1].IsString()) {
    Napi::TypeError::New(env, "color string required").ThrowAsJavaScriptException();
    return;
  }

  double offset = info[0].As<Napi::Number>().DoubleValue();
  if (_isConic && !std::isfinite(offset)) {
    Napi::TypeError::New(env, "offset must be finite").ThrowAsJavaScriptException();
    return;
  }

  short ok;
  std::string str = info[1].As<Napi::String>();
  uint32_t rgba = rgba_from_string(str.c_str(), &ok);

  if (ok) {
    rgba_t color = rgba_create(rgba);
    cairo_pattern_add_color_stop_rgba(
        _pattern
      , offset
      , color.r
      , color.g
      , color.b
      , color.a);
  } else {
    Napi::TypeError::New(env, "parse color failed").ThrowAsJavaScriptException();
  }
}


/*
 * Destroy the pattern.
 */

Gradient::~Gradient() {
  if (_pattern) cairo_pattern_destroy(_pattern);
}
