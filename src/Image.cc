// Copyright (c) 2010 LearnBoost <tj@learnboost.com>

#include "Image.h"
#include "InstanceData.h"
#include "FontLayout.h"

#include "bmp/BMPParser.h"
#include "Canvas.h"
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <new>
#include <cairo-ft.h>

/* Cairo limit:
  * https://lists.cairographics.org/archives/cairo/2010-December/021422.html
  */
static constexpr int canvas_max_side = (1 << 15) - 1;

typedef struct {
  uint8_t *buf;
  unsigned len;
  unsigned pos;
} gif_data_t;

#include <csetjmp>

struct canvas_jpeg_error_mgr: jpeg_error_mgr {
    ImageSurface* surface;
    // decodeJPEGIntoSurface's buffers, which canvas_jpeg_error_exit has to free
    // because its longjmp skips the rest of that function.
    uint8_t* data = nullptr;
    uint8_t* src = nullptr;
    jmp_buf setjmp_buffer;
};

/*
 * Read closure used by loadFromBuffer.
 */

typedef struct {
  std::optional<Napi::Env> env;
  unsigned len;
  uint8_t *buf;
} read_closure_t;

/*
 * Initialize a new ImageSurface (canvas_surface_t wrapper)
 */

ImageSurface::ImageSurface(std::optional<Napi::Env> env) : env(env) {
  data_mode = DATA_IMAGE;
  filename = NULL;
  _data = nullptr;
  _data_len = 0;
  _surface = NULL;
  width = height = 0;
  naturalWidth = naturalHeight = 0;
  state = DEFAULT;
  svgdoc = nullptr;
  _svg_last_width = _svg_last_height = 0;
}

/*
 * Clean up assets and variables.
 */

void
ImageSurface::clearData() {
  if (_surface) {
    cairo_surface_destroy(_surface);
    if (env) Napi::MemoryManagement::AdjustExternalMemory(*env, -_data_len);
    _data_len = 0;
    _surface = NULL;
  }

  delete[] _data;
  _data = nullptr;

  free(filename);
  filename = NULL;

  svgdoc = nullptr;

  width = height = 0;
  naturalWidth = naturalHeight = 0;
  state = DEFAULT;
}

cairo_surface_t*
ImageSurface::transferSurface() {
  cairo_surface_t* surface = _surface;

  if (env) Napi::MemoryManagement::AdjustExternalMemory(*env, -_data_len);
  _data_len = 0;
  _surface = nullptr;
  _data = nullptr;

  return surface;
}

/*
 * Load image data from `buf` by sniffing
 * the bytes to determine format.
 */

cairo_status_t
ImageSurface::loadFromBuffer(uint8_t *buf, unsigned len) {
  clearData();

  if (len == 0) return CAIRO_STATUS_READ_ERROR;

  uint8_t data[4] = {0};
  memcpy(data, buf, len < 4 ? len : 4);

  if (isPNG(data)) return loadPNGFromBuffer(buf, len);

  if (isGIF(data)) {
    return loadGIFFromBuffer(buf, len);
  }

  if (isJPEG(data)) {
    if (DATA_IMAGE == data_mode) return loadJPEGFromBuffer(buf, len);
    if (DATA_MIME == data_mode) return decodeJPEGBufferIntoMimeSurface(buf, len);
    if ((DATA_IMAGE | DATA_MIME) == data_mode) {
      cairo_status_t status;
      status = loadJPEGFromBuffer(buf, len);
      if (status) return status;
      return assignDataAsMime(buf, len, CAIRO_MIME_TYPE_JPEG);
    }
  }

  // confirm svg using first 1000 chars
  // if a very long comment precedes the root <svg> tag, isSVG returns false
  unsigned head_len = (len < 1000 ? len : 1000);
  if (isSVG(buf, head_len))
    return loadSVGFromBuffer(buf, len);

  if (isBMP(buf, len))
    return loadBMPFromBuffer(buf, len);

  this->errorInfo.set("Unsupported image type");
  return CAIRO_STATUS_READ_ERROR;
}

/*
 * Load PNG data from `buf`.
 */

cairo_status_t
ImageSurface::loadPNGFromBuffer(uint8_t *buf, unsigned len) {
  read_closure_t closure{ env, len, buf };
  _surface = cairo_image_surface_create_from_png_stream(readPNG, &closure);
  return cairo_surface_status(_surface);
}

/*
 * Read PNG data.
 */

cairo_status_t
ImageSurface::readPNG(void *c, uint8_t *data, unsigned int len) {
  read_closure_t *closure = (read_closure_t *) c;
  // libpng requests as many bytes as the (attacker-controlled) chunk lengths
  // say; refuse to read past the end of the input instead of over-reading.
  if (len <= closure->len) {
    memcpy(data, closure->buf, len);
    closure->len -= len;
    closure->buf += len;
    return CAIRO_STATUS_SUCCESS;
  }
  return CAIRO_STATUS_READ_ERROR;
}

/*
 * Destroy image and associated surface.
 */

ImageSurface::~ImageSurface() {
  clearData();
}

/*
 * Initiate image loading.
 */

cairo_status_t
ImageSurface::load(std::string& filename) {
  clearData();

  // Clear errno in case some unrelated previous syscall failed
  errno = 0;

  if (this->filename) free(this->filename);
  this->filename = strdup(filename.c_str());

  if (LOADING != state) {
    state = LOADING;
    return loadSurface();
  }
  return CAIRO_STATUS_READ_ERROR;
}

/*
 * Set state, assign dimensions.
 */

void
ImageSurface::loaded() {
  state = COMPLETE;

  width = naturalWidth = cairo_image_surface_get_width(_surface);
  height = naturalHeight = cairo_image_surface_get_height(_surface);
  _data_len = naturalHeight * cairo_image_surface_get_stride(_surface);
  if (env) Napi::MemoryManagement::AdjustExternalMemory(*env, _data_len);
}

/*
 * Returns this image's surface.
 */
cairo_surface_t *ImageSurface::surface() {
  if (svgdoc && (_svg_last_width != width || _svg_last_height != height)) {
    cairo_status_t status = renderSVGToSurface();
    if (status != CAIRO_STATUS_SUCCESS) {
      if (env) Napi::Error::New(*env, cairo_status_to_string(status)).ThrowAsJavaScriptException();
      return nullptr;
    }
  }
  return _surface;
}

/*
 * Load cairo surface from the image src.
 *
 * TODO: support more formats
 * TODO: use node IO or at least thread pool
 */

cairo_status_t
ImageSurface::loadSurface() {
  FILE *stream = fopen(filename, "rb");
  if (!stream) {
    this->errorInfo.set(NULL, "fopen", errno, filename);
    return CAIRO_STATUS_READ_ERROR;
  }
  uint8_t buf[5];
  if (1 != fread(&buf, 5, 1, stream)) {
    fclose(stream);
    return CAIRO_STATUS_READ_ERROR;
  }
  rewind(stream);

  // png
  if (isPNG(buf)) {
    fclose(stream);
    return loadPNG();
  }


  if (isGIF(buf)) {
    return loadGIF(stream);
  }

  if (isJPEG(buf)) {
    return loadJPEG(stream);
  }

  // confirm svg using first 1000 chars
  // if a very long comment precedes the root <svg> tag, isSVG returns false
  uint8_t head[1000] = {0};
  fseek(stream, 0 , SEEK_END);
  long len = ftell(stream);
  unsigned head_len = len < 1000 ? len : 1000;
  unsigned head_size = head_len;
  rewind(stream);
  if (head_size != fread(&head, 1, head_size, stream)) {
    fclose(stream);
    return CAIRO_STATUS_READ_ERROR;
  }
  rewind(stream);
  if (isSVG(head, head_len)) {
    return loadSVG(stream);
  }

  if (isBMP(buf, 2))
    return loadBMP(stream);

  fclose(stream);

  this->errorInfo.set("Unsupported image type");
  return CAIRO_STATUS_READ_ERROR;
}

/*
 * Load PNG.
 */

cairo_status_t
ImageSurface::loadPNG() {
  _surface = cairo_image_surface_create_from_png(filename);
  return cairo_surface_status(_surface);
}

// GIF support

/*
 * Return the alpha color for `gif` at `frame`, or -1.
 */

int
get_gif_transparent_color(GifFileType *gif, int frame) {
  ExtensionBlock *ext = gif->SavedImages[frame].ExtensionBlocks;
  int len = gif->SavedImages[frame].ExtensionBlockCount;
  for (int x = 0; x < len; ++x, ++ext) {
    if (
      ext->Function == GRAPHICS_EXT_FUNC_CODE &&
      ext->ByteCount == 4 &&
      (ext->Bytes[0] & 1)
    ) return ext->Bytes[3];
  }
  return -1;
}

/*
 * Memory GIF reader callback.
 */

int
read_gif_from_memory(GifFileType *gif, GifByteType *buf, int len) {
  gif_data_t *data = (gif_data_t *) gif->UserData;
  if ((data->pos + len) > data->len) len = data->len - data->pos;
  memcpy(buf, data->pos + data->buf, len);
  data->pos += len;
  return len;
}

/*
 * Load GIF.
 */

cairo_status_t
ImageSurface::loadGIF(FILE *stream) {
  struct stat s;
  int fd = fileno(stream);

  // stat
  if (fstat(fd, &s) < 0) {
    fclose(stream);
    return CAIRO_STATUS_READ_ERROR;
  }

  uint8_t *buf = (uint8_t *) malloc(s.st_size);

  if (!buf) {
    fclose(stream);
    this->errorInfo.set(NULL, "malloc", errno);
    return CAIRO_STATUS_NO_MEMORY;
  }

  size_t read = fread(buf, s.st_size, 1, stream);
  fclose(stream);

  cairo_status_t result = CAIRO_STATUS_READ_ERROR;
  if (1 == read) result = loadGIFFromBuffer(buf, s.st_size);
  free(buf);

  return result;
}

/*
 * Load give from `buf` and the given `len`.
 */

cairo_status_t
ImageSurface::loadGIFFromBuffer(uint8_t *buf, unsigned len) {
  int i = 0;
  GifFileType* gif;

  gif_data_t gifd = { buf, len, 0 };

  int errorcode;
  if ((gif = DGifOpen((void*) &gifd, read_gif_from_memory, &errorcode)) == NULL)
    return CAIRO_STATUS_READ_ERROR;

  if (GIF_OK != DGifSlurp(gif)) {
    GIF_CLOSE_FILE(gif);
    return CAIRO_STATUS_READ_ERROR;
  }

  if (gif->SWidth > canvas_max_side || gif->SHeight > canvas_max_side) {
    GIF_CLOSE_FILE(gif);
    return CAIRO_STATUS_INVALID_SIZE;
  }

  width = naturalWidth = gif->SWidth;
  height = naturalHeight = gif->SHeight;

  uint8_t *data = new (std::nothrow) uint8_t[static_cast<size_t>(naturalWidth) * naturalHeight * 4];
  if (!data) {
    GIF_CLOSE_FILE(gif);
    this->errorInfo.set(NULL, "malloc", errno);
    return CAIRO_STATUS_NO_MEMORY;
  }

  GifImageDesc *img = &gif->SavedImages[i].ImageDesc;

  // local colormap takes precedence over global
  ColorMapObject *colormap = img->ColorMap
    ? img->ColorMap
    : gif->SColorMap;

  if (colormap == nullptr) {
    delete[] data;
    GIF_CLOSE_FILE(gif);
    return CAIRO_STATUS_READ_ERROR;
  }

  int colorMask = colormap->ColorCount - 1;

  int bgColor = 0;
  int alphaColor = get_gif_transparent_color(gif, i);
  if (gif->SColorMap) bgColor = (uint8_t) gif->SBackGroundColor;
  else if(alphaColor >= 0) bgColor = alphaColor;

  uint8_t *src_data = (uint8_t*) gif->SavedImages[i].RasterBits;
  uint32_t *dst_data = (uint32_t*) data;

  if (
    naturalWidth == img->Width && naturalHeight == img->Height &&
    img->Top == 0 && img->Left == 0
  ) {
    for (int y = 0; y < naturalHeight; ++y) {
      for (int x = 0; x < naturalWidth; ++x) {
        *dst_data = ((*src_data == alphaColor) ? 0 : 255) << 24
          | colormap->Colors[*src_data & colorMask].Red << 16
          | colormap->Colors[*src_data & colorMask].Green << 8
          | colormap->Colors[*src_data & colorMask].Blue;

        dst_data++;
        src_data++;
      }
    }
  } else {
    // Image frame does not take up whole "screen" and/or it's not placed at
    // (0,0), so we need to position it correctly and fill-in the background
    int bottom = img->Top + img->Height;
    int right = img->Left + img->Width;

    uint32_t bgPixel =
      ((bgColor == alphaColor) ? 0 : 255) << 24
      | colormap->Colors[bgColor & colorMask].Red << 16
      | colormap->Colors[bgColor & colorMask].Green << 8
      | colormap->Colors[bgColor & colorMask].Blue;

    for (int y = 0; y < naturalHeight; ++y) {
      for (int x = 0; x < naturalWidth; ++x) {
        if (y < img->Top || y >= bottom || x < img->Left || x >= right) {
          *dst_data = bgPixel;
          dst_data++;
        } else {
          uint8_t *src_ptr = src_data
            + (y - img->Top) * img->Width
            + (x - img->Left);
          *dst_data = ((*src_ptr == alphaColor) ? 0 : 255) << 24
            | colormap->Colors[*src_ptr & colorMask].Red << 16
            | colormap->Colors[*src_ptr & colorMask].Green << 8
            | colormap->Colors[*src_ptr & colorMask].Blue;
          dst_data++;
        }
      }
    }
  }

  GIF_CLOSE_FILE(gif);

  // New image surface
  _surface = cairo_image_surface_create_for_data(
      data
    , CAIRO_FORMAT_ARGB32
    , naturalWidth
    , naturalHeight
    , cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, naturalWidth));

  cairo_status_t status = cairo_surface_status(_surface);

  if (status) {
    delete[] data;
    return status;
  }

  _data = data;

  return CAIRO_STATUS_SUCCESS;
}

// JPEG support

class BufferReader : public ImageSurface::Reader {
public:
  BufferReader(uint8_t* buf, unsigned len) : _buf(buf), _len(len), _idx(0) {}

  bool hasBytes(unsigned n) const override {
    return n <= _len - _idx;
  }

  uint8_t getNext() override {
    return _buf[_idx++];
  }

  void skipBytes(unsigned n) override {
    if (n < _len - _idx) {
      _idx += n;
    } else {
      _idx = _len;
    }
  }

private:
  uint8_t* _buf; // we do not own this
  unsigned _len;
  unsigned _idx;
};

class StreamReader : public ImageSurface::Reader {
public:
  StreamReader(FILE *stream) : _stream(stream), _len(0), _idx(0) {
    fseek(_stream, 0, SEEK_END);
    _len = ftell(_stream);
    fseek(_stream, 0, SEEK_SET);
  }

  bool hasBytes(unsigned n) const override {
    return n <= _len - _idx;
  }

  uint8_t getNext() override {
    ++_idx;
    return getc(_stream);
  }

  void skipBytes(unsigned n) override {
    if (n < _len - _idx) {
      _idx += n;
    } else {
      _idx = _len;
    }
    fseek(_stream, _idx, SEEK_SET);
  }

private:
  FILE* _stream;
  unsigned _len;
  unsigned _idx;
};

void ImageSurface::jpegToARGB(jpeg_decompress_struct* args, uint8_t* data, uint8_t* src, JPEGDecodeL decode) {
  uint32_t *dst = reinterpret_cast<uint32_t*>(data);
  for (int y = 0; y < naturalHeight; ++y) {
    jpeg_read_scanlines(args, &src, 1);
    uint8_t *pixel = src;
    for (int x = 0; x < naturalWidth; ++x) {
      *dst++ = decode(pixel);
      pixel += args->output_components;
    }
  }
}

/*
 * Takes an initialised jpeg_decompress_struct and decodes the
 * data into _surface.
 */

cairo_status_t
ImageSurface::decodeJPEGIntoSurface(jpeg_decompress_struct *args, Orientation orientation) {
  const unsigned channels = 4;

  uint8_t *data = new (std::nothrow) uint8_t[
    static_cast<size_t>(naturalWidth) * static_cast<size_t>(naturalHeight) * channels
  ];
  if (!data) {
    jpeg_abort_decompress(args);
    jpeg_destroy_decompress(args);
    this->errorInfo.set(NULL, "malloc", errno);
    return CAIRO_STATUS_NO_MEMORY;
  }

  uint8_t *src = new (std::nothrow) uint8_t[static_cast<size_t>(naturalWidth) * args->output_components];
  if (!src) {
    delete[] data;
    jpeg_abort_decompress(args);
    jpeg_destroy_decompress(args);
    this->errorInfo.set(NULL, "malloc", errno);
    return CAIRO_STATUS_NO_MEMORY;
  }

  canvas_jpeg_error_mgr *err = static_cast<canvas_jpeg_error_mgr*>(args->err);
  err->data = data;
  err->src = src;

  // These are the three main cases to handle. libjpeg converts YCCK to CMYK
  // and YCbCr to RGB by default.
  switch (args->out_color_space) {
    case JCS_CMYK:
      jpegToARGB(args, data, src, [](uint8_t const* src) {
        uint16_t k = static_cast<uint16_t>(src[3]);
        uint8_t r = k * src[0] / 255;
        uint8_t g = k * src[1] / 255;
        uint8_t b = k * src[2] / 255;
        return 255 << 24 | r << 16 | g << 8 | b;
      });
      break;
    case JCS_RGB:
      jpegToARGB(args, data, src, [](uint8_t const* src) {
        uint8_t r = src[0], g = src[1], b = src[2];
        return 255 << 24 | r << 16 | g << 8 | b;
      });
      break;
    case JCS_GRAYSCALE:
      jpegToARGB(args, data, src, [](uint8_t const* src) {
        uint8_t v = src[0];
        return 255 << 24 | v << 16 | v << 8 | v;
      });
      break;
    default:
      delete[] src;
      delete[] data;
      jpeg_destroy_decompress(args);
      this->errorInfo.set("Unsupported JPEG encoding");
      return CAIRO_STATUS_READ_ERROR;
  }

  jpeg_finish_decompress(args);
  jpeg_destroy_decompress(args);
  delete[] src;

  updateDimensionsForOrientation(orientation);

  cairo_status_t status = rotatePixels(
    data,
    static_cast<size_t>(naturalWidth),
    static_cast<size_t>(naturalHeight),
    channels,
    orientation
  );

  if (status) {
    delete[] data;
    return status;
  }

  _data = data;
  _surface = cairo_image_surface_create_for_data(
    data,
    CAIRO_FORMAT_ARGB32,
    naturalWidth,
    naturalHeight,
    cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, naturalWidth)
  );

  return cairo_surface_status(_surface);
}

/*
 * Callback to recover from jpeg errors
 */

static void canvas_jpeg_error_exit(j_common_ptr cinfo) {
  canvas_jpeg_error_mgr *cjerr = static_cast<canvas_jpeg_error_mgr*>(cinfo->err);
  cjerr->output_message(cinfo);
  delete[] cjerr->data;
  cjerr->data = nullptr;
  delete[] cjerr->src;
  cjerr->src = nullptr;
  // Return control to the setjmp point
  longjmp(cjerr->setjmp_buffer, 1);
}

// Capture libjpeg errors instead of writing stdout
static void canvas_jpeg_output_message(j_common_ptr cinfo) {
  canvas_jpeg_error_mgr *cjerr = static_cast<canvas_jpeg_error_mgr*>(cinfo->err);
  char buff[JMSG_LENGTH_MAX];
  cjerr->format_message(cinfo, buff);
  // (Only the last message will be returned to JS land.)
  cjerr->surface->errorInfo.set(buff);
}

/*
 * Takes a jpeg data buffer and assigns it as mime data to a
 * dummy surface
 */

cairo_status_t
ImageSurface::decodeJPEGBufferIntoMimeSurface(uint8_t *buf, unsigned len) {
  // TODO: remove this duplicate logic
  // JPEG setup
  struct jpeg_decompress_struct args;
  struct canvas_jpeg_error_mgr err;

  err.surface = this;
  args.err = jpeg_std_error(&err);
  args.err->error_exit = canvas_jpeg_error_exit;
  args.err->output_message = canvas_jpeg_output_message;

  // Establish the setjmp return context for canvas_jpeg_error_exit to use
  if (setjmp(err.setjmp_buffer)) {
    // If we get here, the JPEG code has signaled an error.
    // We need to clean up the JPEG object, close the input file, and return.
    jpeg_destroy_decompress(&args);
    return CAIRO_STATUS_READ_ERROR;
  }

  jpeg_create_decompress(&args);

  jpeg_mem_src(&args, buf, len);

  jpeg_read_header(&args, TRUE);
  jpeg_start_decompress(&args);

  if (args.output_width > static_cast<unsigned>(canvas_max_side) ||
      args.output_height > static_cast<unsigned>(canvas_max_side)) {
    jpeg_destroy_decompress(&args);
    return CAIRO_STATUS_INVALID_SIZE;
  }
  width = naturalWidth = static_cast<int>(args.output_width);
  height = naturalHeight = static_cast<int>(args.output_height);

  BufferReader reader(buf, len);
  Orientation orientation = getExifOrientation(reader);
  updateDimensionsForOrientation(orientation);

  // 8 pixels per byte using Alpha Channel format to reduce memory requirement.
  int stride = cairo_format_stride_for_width(CAIRO_FORMAT_A1, naturalWidth);
  if (stride == -1) [[unlikely]] {
    jpeg_destroy_decompress(&args);
    return CAIRO_STATUS_INVALID_SIZE;
  }
  size_t buf_size = static_cast<size_t>(naturalHeight) * static_cast<size_t>(stride);
  uint8_t *data = new (std::nothrow) uint8_t[buf_size]{};
  if (!data) {
    jpeg_destroy_decompress(&args);
    this->errorInfo.set(NULL, "malloc", errno);
    return CAIRO_STATUS_NO_MEMORY;
  }

  // New image surface
  _surface = cairo_image_surface_create_for_data(
      data
    , CAIRO_FORMAT_A1
    , naturalWidth
    , naturalHeight
    , stride);

  // Cleanup
  jpeg_abort_decompress(&args);
  jpeg_destroy_decompress(&args);
  cairo_status_t status = cairo_surface_status(_surface);

  if (status) {
    delete[] data;
    return status;
  }

  _data = data;

  return assignDataAsMime(buf, len, CAIRO_MIME_TYPE_JPEG);
}

/*
 * Helper function for disposing of a mime data closure.
 */

void
clearMimeData(void *closure) {
  read_closure_t* c = static_cast<read_closure_t *>(closure);
  if (c->env) Napi::MemoryManagement::AdjustExternalMemory(*c->env, (int)c->len);
  free(c->buf);
  free(closure);
}

/*
 * Assign a given buffer as mime data against the surface.
 * The provided buffer will be copied, and the copy will
 * be automatically freed when the surface is destroyed.
 */

cairo_status_t
ImageSurface::assignDataAsMime(uint8_t *data, unsigned len, const char *mime_type) {
  uint8_t *mime_data = (uint8_t *) malloc(len);
  if (!mime_data) {
    this->errorInfo.set(NULL, "malloc", errno);
    return CAIRO_STATUS_NO_MEMORY;
  }

  read_closure_t *mime_closure = (read_closure_t *) malloc(sizeof(read_closure_t));
  if (!mime_closure) {
    free(mime_data);
    this->errorInfo.set(NULL, "malloc", errno);
    return CAIRO_STATUS_NO_MEMORY;
  }

  memcpy(mime_data, data, len);

  mime_closure->env = env;
  mime_closure->buf = mime_data;
  mime_closure->len = len;

  if (env) Napi::MemoryManagement::AdjustExternalMemory(*env, len);

  cairo_status_t status = cairo_surface_set_mime_data(_surface
    , mime_type
    , mime_data
    , len
    , clearMimeData
    , mime_closure);

  // On failure cairo does not take ownership, so clearMimeData never runs
  if (status != CAIRO_STATUS_SUCCESS) {
    if (env) Napi::MemoryManagement::AdjustExternalMemory(*env, -(int64_t)len);
    free(mime_data);
    free(mime_closure);
  }

  return status;
}

/*
 * Load jpeg from buffer.
 */

cairo_status_t
ImageSurface::loadJPEGFromBuffer(uint8_t *buf, unsigned len) {
  BufferReader reader(buf, len);
  Orientation orientation = getExifOrientation(reader);

  // TODO: remove this duplicate logic
  // JPEG setup
  struct jpeg_decompress_struct args;
  struct canvas_jpeg_error_mgr err;

  err.surface = this;
  args.err = jpeg_std_error(&err);
  args.err->error_exit = canvas_jpeg_error_exit;
  args.err->output_message = canvas_jpeg_output_message;

  // Establish the setjmp return context for canvas_jpeg_error_exit to use
  if (setjmp(err.setjmp_buffer)) {
    // If we get here, the JPEG code has signaled an error.
    // We need to clean up the JPEG object, close the input file, and return.
    jpeg_destroy_decompress(&args);
    return CAIRO_STATUS_READ_ERROR;
  }

  jpeg_create_decompress(&args);

  jpeg_mem_src(&args, buf, len);

  jpeg_read_header(&args, TRUE);
  jpeg_start_decompress(&args);

  if (args.output_width > static_cast<unsigned>(canvas_max_side) ||
      args.output_height > static_cast<unsigned>(canvas_max_side)) {
    jpeg_destroy_decompress(&args);
    return CAIRO_STATUS_INVALID_SIZE;
  }
  width = naturalWidth = static_cast<int>(args.output_width);
  height = naturalHeight = static_cast<int>(args.output_height);

  return decodeJPEGIntoSurface(&args, orientation);
}

/*
 * Load JPEG, convert RGB to ARGB.
 */

cairo_status_t
ImageSurface::loadJPEG(FILE *stream) {
  cairo_status_t status;

  if (data_mode == DATA_IMAGE) { // Can lazily read in the JPEG.
    Orientation orientation = NORMAL;
    {
    StreamReader reader(stream);
    orientation = getExifOrientation(reader);
    rewind(stream);
    }

    // JPEG setup
    struct jpeg_decompress_struct args;
    struct canvas_jpeg_error_mgr err;

    err.surface = this;
    args.err = jpeg_std_error(&err);
    args.err->error_exit = canvas_jpeg_error_exit;
    args.err->output_message = canvas_jpeg_output_message;

    // Establish the setjmp return context for canvas_jpeg_error_exit to use
    if (setjmp(err.setjmp_buffer)) {
      // If we get here, the JPEG code has signaled an error.
      // We need to clean up the JPEG object, close the input file, and return.
      jpeg_destroy_decompress(&args);
      return CAIRO_STATUS_READ_ERROR;
    }

    jpeg_create_decompress(&args);

    jpeg_stdio_src(&args, stream);

    jpeg_read_header(&args, TRUE);
    jpeg_start_decompress(&args);

    if (args.output_width > static_cast<unsigned>(canvas_max_side) ||
        args.output_height > static_cast<unsigned>(canvas_max_side)) {
      jpeg_destroy_decompress(&args);
      return CAIRO_STATUS_INVALID_SIZE;
    }
    width = naturalWidth = static_cast<int>(args.output_width);
    height = naturalHeight = static_cast<int>(args.output_height);

    status = decodeJPEGIntoSurface(&args, orientation);
    fclose(stream);
  } else { // We'll need the actual source jpeg data, so read fully.
    uint8_t *buf;
    unsigned len;

    fseek(stream, 0, SEEK_END);
    len = ftell(stream);
    fseek(stream, 0, SEEK_SET);

    buf = (uint8_t *) malloc(len);
    if (!buf) {
      this->errorInfo.set(NULL, "malloc", errno);
      return CAIRO_STATUS_NO_MEMORY;
    }

    if (fread(buf, len, 1, stream) != 1) {
      status = CAIRO_STATUS_READ_ERROR;
    } else if ((DATA_IMAGE | DATA_MIME) == data_mode) {
      status = loadJPEGFromBuffer(buf, len);
      if (!status) status = assignDataAsMime(buf, len, CAIRO_MIME_TYPE_JPEG);
    } else if (DATA_MIME == data_mode) {
      status = decodeJPEGBufferIntoMimeSurface(buf, len);
    }
    else {
      status = CAIRO_STATUS_READ_ERROR;
    }

    fclose(stream);
    free(buf);
  }

  return status;
}

/*
 * Returns the Exif orientation if one exists, otherwise returns NORMAL
 */

ImageSurface::Orientation
ImageSurface::getExifOrientation(Reader& jpeg) {
  static const uint8_t kJpegStartOfImage{0xd8};
  static const uint8_t kJpegStartOfFrameBaseline{0xc0};
  static const uint8_t kJpegStartOfFrameProgressive{0xc2};
  static const uint8_t kJpegHuffmanTable{0xc4};
  static const uint8_t kJpegQuantizationTable{0xdb};
  static const uint8_t kJpegRestartInterval{0xdd};
  static const uint8_t kJpegComment{0xfe};
  static const uint8_t kJpegStartOfScan{0xda};
  static const uint8_t kJpegApp0{0xe0};
  static const uint8_t kJpegApp1{0xe1};

  // Find the Exif tag (if it exists)
  int exif_len = 0;
  while (jpeg.hasBytes(1)) {
    while (jpeg.hasBytes(1) && jpeg.getNext() != 0xff) {
      // noop
    }
    if (jpeg.hasBytes(1)) {
      uint8_t tag = jpeg.getNext();
      switch (tag) {
        case kJpegStartOfImage:
          break; // beginning of file, no extra bytes
        case kJpegRestartInterval:
          jpeg.skipBytes(4);
          break;
        case kJpegStartOfFrameBaseline:
        case kJpegStartOfFrameProgressive:
        case kJpegHuffmanTable:
        case kJpegQuantizationTable:
        case kJpegComment:
        case kJpegApp0:
        case kJpegApp1: {
          if (jpeg.hasBytes(2)) {
            uint16_t tag_len = 0;
            tag_len |= jpeg.getNext() << 8;
            tag_len |= jpeg.getNext();
            // The tag length includes the two bytes for the length
            uint16_t tag_content_len = std::max(0, tag_len - 2);
            // Tag length goes beyond EOF
            if (!jpeg.hasBytes(tag_content_len)) return NORMAL;
            if (tag != kJpegApp1) {
              jpeg.skipBytes(tag_content_len); // skip JPEG tags we ignore.
            } else if (!jpeg.hasBytes(6)) {
              jpeg.skipBytes(tag_content_len); // too short to have "Exif\0\0"
            } else {
              if (jpeg.getNext() == 'E' && jpeg.getNext() == 'x' &&
                  jpeg.getNext() == 'i' && jpeg.getNext() == 'f' &&
                  jpeg.getNext() == '\0' && jpeg.getNext() == '\0') {
                  exif_len = tag_content_len - 6;
                  goto exif_found;
              } else {
                jpeg.skipBytes(tag_content_len); // too short to have "Exif\0\0"
              }
            }
          } else {
            return NORMAL; // shouldn't happen: corrupt file or we have a bug
          }
          break;
        }
        case kJpegStartOfScan:
        default:
          return NORMAL; // got to the image, apparently no exif tags here
      }
    }
  }

  return NORMAL;

exif_found:
  // Parse exif if it exists. The first two bytes of TIFF header are "II" if
  // little-endian ("Intel") and "MM" if big-endian ("Motorola")
  if (!jpeg.hasBytes(1)) return NORMAL;
  const bool isLE = (jpeg.getNext() == 'I');
  jpeg.skipBytes(3); // +1 for the other I/M, +2 for 0x002a

  auto readUint16Little = [](Reader &jpeg) -> uint16_t {
    uint16_t val = uint16_t(jpeg.getNext());
    val |= uint16_t(jpeg.getNext()) << 8;
    return val;
  };
  auto readUint32Little = [](Reader &jpeg) -> uint32_t {
    uint32_t val = uint32_t(jpeg.getNext());
    val |= uint32_t(jpeg.getNext()) << 8;
    val |= uint32_t(jpeg.getNext()) << 16;
    val |= uint32_t(jpeg.getNext()) << 24;
    return val;
  };
  auto readUint16Big = [](Reader &jpeg) -> uint16_t {
    uint16_t val = uint16_t(jpeg.getNext()) << 8;
    val |= uint16_t(jpeg.getNext());
    return val;
  };
  auto readUint32Big = [](Reader &jpeg) -> uint32_t {
    uint32_t val = uint32_t(jpeg.getNext()) << 24;
    val |= uint32_t(jpeg.getNext()) << 16;
    val |= uint32_t(jpeg.getNext()) << 8;
    val |= uint32_t(jpeg.getNext());
    return val;
  };
  // The first two bytes of TIFF header are "II" if little-endian ("Intel")
  // and "MM" if big-endian ("Motorola")
  auto readUint32 = [readUint32Little, readUint32Big, isLE](Reader &jpeg) -> uint32_t {
    return isLE ? readUint32Little(jpeg) : readUint32Big(jpeg);
  };
  auto readUint16 = [readUint16Little, readUint16Big, isLE](Reader &jpeg) -> uint16_t {
    return isLE ? readUint16Little(jpeg) : readUint16Big(jpeg);
  };
  // offset to the IFD0 (offset from beginning of TIFF header, II/MM,
  // which is 8 bytes before where we are after reading the uint32)
  jpeg.skipBytes(readUint32(jpeg) - 8);

  // Read the IFD0 ("Image File Directory 0")
  // | NN |                     n entries in directory (2 bytes)
  // | TT | tt | nnnn | vvvv |  entry:  tag (2b), data type (2b),
  //                                    n components (4b), value/offset (4b)
  if (!jpeg.hasBytes(2)) return NORMAL;
  uint16_t nEntries = readUint16(jpeg);

  for (uint16_t i = 0; i < nEntries && jpeg.hasBytes(2); ++i) {
    uint16_t tag = readUint16(jpeg);
    // The entry is 12 bytes. We already read the 2 bytes for the tag.
    jpeg.skipBytes(6); // skip 2 for the data type, skip 4 n components.
    if (!jpeg.hasBytes(2)) return NORMAL;
    if (tag == 0x112) {
      switch (readUint16(jpeg)) {  // orientation tag is always one uint16
        case 1: return NORMAL;
        case 2: return MIRROR_HORIZ;
        case 3: return ROTATE_180;
        case 4: return MIRROR_VERT;
        case 5: return MIRROR_HORIZ_AND_ROTATE_270_CW;
        case 6: return ROTATE_90_CW;
        case 7: return MIRROR_HORIZ_AND_ROTATE_90_CW;
        case 8: return ROTATE_270_CW;
        default: return NORMAL;
      }
    } else {
      jpeg.skipBytes(4); // skip the four bytes for the value
    }
  }

  return NORMAL;
}

/*
 * Updates the dimensions of the bitmap according to the orientation
 */

void ImageSurface::updateDimensionsForOrientation(Orientation orientation) {
  switch (orientation) {
    case ROTATE_90_CW:
    case ROTATE_270_CW:
    case MIRROR_HORIZ_AND_ROTATE_90_CW:
    case MIRROR_HORIZ_AND_ROTATE_270_CW: {
      int tmp = naturalWidth;
      naturalWidth = naturalHeight;
      naturalHeight = tmp;
      tmp = width;
      width = height;
      height = tmp;
      break;
    }
    case NORMAL:
    case MIRROR_HORIZ:
    case MIRROR_VERT:
    case ROTATE_180:
    default: {
      break;
    }
  }
}

/*
 * Rotates the pixels to the correct orientation.
 */

cairo_status_t
ImageSurface::rotatePixels(uint8_t* pixels, size_t width, size_t height, unsigned channels,
                    Orientation orientation) {
  auto swapPixel = [channels](uint8_t* pixels, size_t src_idx, size_t dst_idx) {
    uint8_t tmp;
    for (unsigned i = 0; i < channels; ++i) {
      tmp = pixels[src_idx + i];
      pixels[src_idx + i] = pixels[dst_idx + i];
      pixels[dst_idx + i] = tmp;
    }
  };

  auto mirrorHoriz = [swapPixel](uint8_t* pixels, size_t width, size_t height, unsigned channels) {
    size_t midX = width / 2; // ok to truncate if odd, since we don't swap a center pixel
    for (size_t y = 0; y < height; ++y) {
      for (size_t x = 0; x < midX; ++x) {
        size_t orig_idx = (y * width + x) * channels;
        size_t new_idx = (y * width + width - 1 - x) * channels;
        swapPixel(pixels, orig_idx, new_idx);
      }
    }
  };

  auto mirrorVert = [swapPixel](uint8_t* pixels, size_t width, size_t height, unsigned channels) {
    size_t midY = height / 2; // ok to truncate if odd, since we don't swap a center pixel
    for (size_t y = 0; y < midY; ++y) {
      for (size_t x = 0; x < width; ++x) {
        size_t orig_idx = (y * width + x) * channels;
        size_t new_idx = ((height - y - 1) * width + x) * channels;
        swapPixel(pixels, orig_idx, new_idx);
      }
    }
  };

  auto rotate90 = [](uint8_t* pixels, size_t width, size_t height, unsigned channels) -> cairo_status_t {
    const size_t n_bytes = width * height * channels;
    uint8_t *unrotated = new (std::nothrow) uint8_t[n_bytes];
    if (!unrotated) {
        return CAIRO_STATUS_NO_MEMORY;
    }
    std::memcpy(unrotated, pixels, n_bytes);
    for (size_t y = 0; y < height; ++y) {
      for (size_t x = 0; x < width ; ++x) {
        size_t orig_idx = (y * width + x) * channels;
        size_t new_idx = (x * height + height - 1 - y) * channels;
        std::memcpy(pixels + new_idx, unrotated + orig_idx, channels);
      }
    }
    delete[] unrotated;
    return CAIRO_STATUS_SUCCESS;
  };

  auto rotate270 = [](uint8_t* pixels, size_t width, size_t height, unsigned channels) -> cairo_status_t {
    const size_t n_bytes = width * height * channels;
    uint8_t *unrotated = new (std::nothrow) uint8_t[n_bytes];
    if (!unrotated) {
        return CAIRO_STATUS_NO_MEMORY;
    }
    std::memcpy(unrotated, pixels, n_bytes);
    for (size_t y = 0; y < height; ++y) {
      for (size_t x = 0; x < width ; ++x) {
        size_t orig_idx = (y * width + x) * channels;
        size_t new_idx = ((width - 1 - x) * height + y) * channels;
        std::memcpy(pixels + new_idx, unrotated + orig_idx, channels);
      }
    }
    delete[] unrotated;
    return CAIRO_STATUS_SUCCESS;
  };

  switch (orientation) {
    case MIRROR_HORIZ:
      mirrorHoriz(pixels, width, height, channels);
      break;
    case MIRROR_VERT:
      mirrorVert(pixels, width, height, channels);
      break;
    case ROTATE_180:
      mirrorHoriz(pixels, width, height, channels);
      mirrorVert(pixels, width, height, channels);
      break;
    case ROTATE_90_CW:
      return rotate90(pixels, height, width, channels); // swap w/h because we need orig w/h
    case ROTATE_270_CW:
      return rotate270(pixels, height, width, channels); // swap w/h because we need orig w/h
    case MIRROR_HORIZ_AND_ROTATE_90_CW:
      mirrorHoriz(pixels, height, width, channels); // swap w/h because we need orig w/h
      return rotate90(pixels, height, width, channels);
    case MIRROR_HORIZ_AND_ROTATE_270_CW:
      mirrorHoriz(pixels, height, width, channels); // swap w/h because we need orig w/h
      return rotate270(pixels, height, width, channels);
    case NORMAL:
    default:
      break;
  }
  return CAIRO_STATUS_SUCCESS;
}

static cairo_surface_t*
lunasvg_decoder(void*, char* data, int length) {
  ImageSurface bitmap(std::nullopt);
  bitmap.loadFromBuffer((uint8_t*)data, length);
  return bitmap.transferSurface();
}

static lunasvg::FontFace
lunasvg_retriever(
  void* closure,
  const std::string& family,
  bool bold,
  bool italic
) {
  Napi::Env* env = (Napi::Env*)closure;
  lunasvg::FontFace face;

  if (!env) return face;

  InstanceData* data = env->GetInstanceData<InstanceData>();

  std::vector<std::string> fallbacks;
  // family is empty when lunasvg is at the end of the font family list
  if (family.empty()) data->fontManager.populateFallbackFonts(fallbacks, SCRIPT_LATIN);

  FontProperties properties;
  properties.families.push_back(family);
  if (bold) properties.weight = 700;
  if (italic) properties.style = FontStyle::Italic;
  std::vector<FontDescriptor*> matches = data->fontManager.query(
      properties,
      data->cppFontSet,
      fallbacks
  );

  if (matches.size() > 0) {
    FontDescriptor* first = matches[0];
    first->load(data->ft());
    if (first->hbfont) {
      hb_font_t* hbfont = first->hbfont.get();
      hb_position_t position;
      hb_ot_metrics_get_position_with_fallback(hbfont, HB_OT_METRICS_TAG_HORIZONTAL_ASCENDER, &position);
      face.m_ascent = position;
      hb_ot_metrics_get_position_with_fallback(hbfont, HB_OT_METRICS_TAG_HORIZONTAL_DESCENDER, &position);
      face.m_descent = position;
      hb_ot_metrics_get_position_with_fallback(hbfont, HB_OT_METRICS_TAG_HORIZONTAL_LINE_GAP, &position);
      face.m_lineGap = position;
      hb_ot_metrics_get_position_with_fallback(hbfont, HB_OT_METRICS_TAG_X_HEIGHT, &position);
      face.m_xHeight = position;
    }
  }

  return face;
}

static FontProperties
lunasvg_font_to_properties(const lunasvg::Font& font) {
  FontProperties properties;
  properties.size = font.m_size;
  properties.weight = font.m_bold ? 700 : 400;
  properties.style = font.m_italic ? FontStyle::Italic : FontStyle::Normal;
  properties.families = font.m_families;
  return properties;
}

static double
lunasvg_measurer(
  void* closure,
  const std::u32string_view text,
  const lunasvg::Font& font
) {
  Napi::Env* env = (Napi::Env*)closure;

  if (!env) return 0.0;

  InstanceData* data = env->GetInstanceData<InstanceData>();

  std::u32string text_copy(text);

  TextLayout layout = layoutText<char32_t>(
    data,
    "en-US",
    "ltr",
    lunasvg_font_to_properties(font),
    TEXT_BASELINE_ALPHABETIC,
    TEXT_ALIGNMENT_LEFT,
    text_copy.data(),
    text_copy.size()
  );

  return layout.width;
}

static void
lunasvg_painter(
  void* closure,
  cairo_t* cr,
  const std::u32string_view text,
  const lunasvg::Font& font,
  float strokeWidth
) {
  Napi::Env* env = (Napi::Env*)closure;

  if (!env) return;

  InstanceData* data = env->GetInstanceData<InstanceData>();

  std::u32string text_copy(text);

  TextLayout layout = layoutText<char32_t>(
    data,
    "en-US",
    "ltr",
    lunasvg_font_to_properties(font),
    TEXT_BASELINE_ALPHABETIC,
    TEXT_ALIGNMENT_LEFT,
    text_copy.data(),
    text_copy.size()
  );

  paintLayout(cr, layout, [cr, strokeWidth](cairo_glyph_t* glyphs, size_t num_glyphs) {
    if (strokeWidth < 0) {
      cairo_show_glyphs(cr, glyphs, num_glyphs);
    } else {
      cairo_glyph_path(cr, glyphs, num_glyphs);
    }
  });

  if (strokeWidth < 0) {
    cairo_fill(cr);
  } else {
    cairo_stroke(cr);
  }
}

/*
 * Load SVG from buffer
 */

cairo_status_t
ImageSurface::loadSVGFromBuffer(uint8_t *buf, unsigned len) {
  lunasvg::GraphicsCallbacks callbacks = lunasvg::GraphicsCallbacks{
    .retriever = lunasvg_retriever,
    .decoder = lunasvg_decoder,
    .painter = lunasvg_painter,
    .measurer = lunasvg_measurer,
    .closure = env ? &*env : nullptr
  };

  svgdoc = lunasvg::Document::loadFromData((char*)buf, len, callbacks);

  if (!svgdoc) return CAIRO_STATUS_READ_ERROR;

  width = naturalWidth = svgdoc->width();
  height = naturalHeight = svgdoc->height();

  if (width <= 0 || height <= 0) {
    this->errorInfo.set("Width and height must be set on the svg element");
    return CAIRO_STATUS_READ_ERROR;
  }

  return renderSVGToSurface();
}

/*
 * Renders the lunasvg document to this image's surface
 */

cairo_status_t
ImageSurface::renderSVGToSurface() {
  cairo_status_t status;

  if (_surface) cairo_surface_destroy(_surface);
  lunasvg::Bitmap bitmap = svgdoc->renderToBitmap(width, height, 0);
  status = cairo_surface_status(bitmap.surface());
  if (status != CAIRO_STATUS_SUCCESS) return status;
  _surface = cairo_surface_reference(bitmap.surface());

  _svg_last_width = width;
  _svg_last_height = height;

  return status;
}

/*
 * Load SVG
 */

cairo_status_t
ImageSurface::loadSVG(FILE *stream) {
  struct stat s;
  int fd = fileno(stream);

  // stat
  if (fstat(fd, &s) < 0) {
    fclose(stream);
    return CAIRO_STATUS_READ_ERROR;
  }

  uint8_t *buf = (uint8_t *) malloc(s.st_size);

  if (!buf) {
    fclose(stream);
    return CAIRO_STATUS_NO_MEMORY;
  }

  size_t read = fread(buf, s.st_size, 1, stream);
  fclose(stream);

  cairo_status_t result = CAIRO_STATUS_READ_ERROR;
  if (1 == read) result = loadSVGFromBuffer(buf, s.st_size);
  free(buf);

  return result;
}

/*
 * Load BMP from buffer.
 */

cairo_status_t ImageSurface::loadBMPFromBuffer(uint8_t *buf, unsigned len){
  BMPParser::Parser parser;

  // Reversed ARGB32 with pre-multiplied alpha
  uint8_t pixFmt[5] = {2, 1, 0, 3, 1};
  parser.parse(buf, len, pixFmt);

  if (parser.getStatus() != BMPParser::Status::OK) {
    errorInfo.reset();
    errorInfo.message = parser.getErrMsg();
    return CAIRO_STATUS_READ_ERROR;
  }

  width = naturalWidth = parser.getWidth();
  height = naturalHeight = parser.getHeight();
  uint8_t *data = parser.getImgd();

  _surface = cairo_image_surface_create_for_data(
    data,
    CAIRO_FORMAT_ARGB32,
    width,
    height,
    cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, width)
  );

  // No need to delete the data
  cairo_status_t status = cairo_surface_status(_surface);
  if (status) return status;

  _data = data;
  parser.clearImgd();

  return CAIRO_STATUS_SUCCESS;
}

/*
 * Load BMP.
 */

cairo_status_t ImageSurface::loadBMP(FILE *stream){
  struct stat s;
  int fd = fileno(stream);

  // Stat
  if (fstat(fd, &s) < 0) {
    fclose(stream);
    return CAIRO_STATUS_READ_ERROR;
  }

  uint8_t *buf = new (std::nothrow) uint8_t[s.st_size];

  if (!buf) {
    fclose(stream);
    errorInfo.set(NULL, "malloc", errno);
    return CAIRO_STATUS_NO_MEMORY;
  }

  size_t read = fread(buf, s.st_size, 1, stream);
  fclose(stream);

  cairo_status_t result = CAIRO_STATUS_READ_ERROR;
  if (read == 1) result = loadBMPFromBuffer(buf, s.st_size);
  delete[] buf;

  return result;
}

/*
 * Return UNKNOWN, SVG, GIF, JPEG, or PNG based on the filename.
 */

ImageSurface::type
ImageSurface::extension(const char *filename) {
  size_t len = strlen(filename);
  filename += len;
  if (len >= 5 && 0 == strcmp(".jpeg", filename - 5)) return ImageSurface::JPEG;
  if (len >= 4 && 0 == strcmp(".gif", filename - 4)) return ImageSurface::GIF;
  if (len >= 4 && 0 == strcmp(".jpg", filename - 4)) return ImageSurface::JPEG;
  if (len >= 4 && 0 == strcmp(".png", filename - 4)) return ImageSurface::PNG;
  if (len >= 4 && 0 == strcmp(".svg", filename - 4)) return ImageSurface::SVG;
  return ImageSurface::UNKNOWN;
}

/*
 * Sniff bytes 0..1 for JPEG's magic number ff d8.
 */

int
ImageSurface::isJPEG(uint8_t *data) {
  return 0xff == data[0] && 0xd8 == data[1];
}

/*
 * Sniff bytes 0..2 for "GIF".
 */

int
ImageSurface::isGIF(uint8_t *data) {
  return 'G' == data[0] && 'I' == data[1] && 'F' == data[2];
}

/*
 * Sniff bytes 1..3 for "PNG".
 */

int
ImageSurface::isPNG(uint8_t *data) {
  return 'P' == data[1] && 'N' == data[2] && 'G' == data[3];
}

/*
 * Skip "<?" and "<!" tags to test if root tag starts "<svg"
 */
int
ImageSurface::isSVG(uint8_t *data, unsigned len) {
  for (unsigned i = 3; i < len; i++) {
    if ('<' == data[i-3]) {
      switch (data[i-2]) {
        case '?':
        case '!':
          break;
        case 's':
          return ('v' == data[i-1] && 'g' == data[i]);
        default:
          return false;
      }
    }
  }
  return false;
}

/*
 * Check for valid BMP signatures
 */

int ImageSurface::isBMP(uint8_t *data, unsigned len) {
  if(len < 2) return false;
  std::string sig = std::string(1, (char)data[0]) + (char)data[1];
  return sig == "BM" ||
         sig == "BA" ||
         sig == "CI" ||
         sig == "CP" ||
         sig == "IC" ||
         sig == "PT";
}

void
Image::Initialize(Napi::Env& env, Napi::Object& exports) {
  InstanceData *data = env.GetInstanceData<InstanceData>();
  Napi::HandleScope scope(env);

  Napi::Function ctor = DefineClass(env, "Image", {
    InstanceAccessor<&Image::GetComplete>("complete", napi_default_jsproperty),
    InstanceAccessor<&Image::GetWidth, &Image::SetWidth>("width", napi_default_jsproperty),
    InstanceAccessor<&Image::GetHeight, &Image::SetHeight>("height", napi_default_jsproperty),
    InstanceAccessor<&Image::GetNaturalWidth>("naturalWidth", napi_default_jsproperty),
    InstanceAccessor<&Image::GetNaturalHeight>("naturalHeight", napi_default_jsproperty),
    InstanceAccessor<&Image::GetDataMode, &Image::SetDataMode>("dataMode", napi_default_jsproperty),
    StaticValue("MODE_IMAGE", Napi::Number::New(env, ImageSurface::DATA_IMAGE), napi_default_jsproperty),
    StaticValue("MODE_MIME", Napi::Number::New(env, ImageSurface::DATA_MIME), napi_default_jsproperty)
  });

  // Used internally in lib/image.js
  exports.Set("GetSource", Napi::Function::New(env, &GetSource));
  exports.Set("SetSource", Napi::Function::New(env, &SetSource));

  data->ImageCtor = Napi::Persistent(ctor);
  exports.Set("Image", ctor);
}

/*
 * Initialize a new Image.
 */

Image::Image(const Napi::CallbackInfo& info) : ObjectWrap<Image>(info), env(info.Env()) , surface(env) {
  InstanceData* data = env.GetInstanceData<InstanceData>();
  info.This().As<Napi::Object>().TypeTag(&data->tags.Image);
  info.This().ToObject().Unwrap().Set("onload", env.Null());
  info.This().ToObject().Unwrap().Set("onerror", env.Null());
}

/*
 * Get complete boolean.
 */

Napi::Value
Image::GetComplete(const Napi::CallbackInfo& info) {
  return Napi::Boolean::New(env, true);
}

/*
 * Get dataMode.
 */

Napi::Value
Image::GetDataMode(const Napi::CallbackInfo& info) {
  return Napi::Number::New(env, surface.data_mode);
}

/*
 * Set dataMode.
 */

void
Image::SetDataMode(const Napi::CallbackInfo& info, const Napi::Value& value) {
  if (value.IsNumber()) {
    int mode = value.As<Napi::Number>().Uint32Value();
    surface.data_mode = (ImageSurface::data_mode_t) mode;
  }
}

/*
 * Get natural width
 */

Napi::Value
Image::GetNaturalWidth(const Napi::CallbackInfo& info) {
  return Napi::Number::New(env, surface.naturalWidth);
}

/*
 * Get width.
 */

Napi::Value
Image::GetWidth(const Napi::CallbackInfo& info) {
  return Napi::Number::New(env, surface.width);
}

/*
 * Set width.
 */

void
Image::SetWidth(const Napi::CallbackInfo& info, const Napi::Value& value) {
  if (value.IsNumber()) {
    surface.width = value.As<Napi::Number>().Uint32Value();
  }
}

/*
 * Get natural height
 */

Napi::Value
Image::GetNaturalHeight(const Napi::CallbackInfo& info) {
  return Napi::Number::New(env, surface.naturalHeight);
}

/*
 * Get height.
 */

Napi::Value
Image::GetHeight(const Napi::CallbackInfo& info) {
  return Napi::Number::New(env, surface.height);
}
/*
 * Set height.
 */

void
Image::SetHeight(const Napi::CallbackInfo& info, const Napi::Value& value) {
  if (value.IsNumber()) {
    surface.height = value.As<Napi::Number>().Uint32Value();
  }
}

/*
 * Get src path.
 */

Napi::Value
Image::GetSource(const Napi::CallbackInfo& info){
  Napi::Env env = info.Env();
  Napi::Object This = info.This().As<Napi::Object>();
  InstanceData* data = env.GetInstanceData<InstanceData>();

  if (!This.CheckTypeTag(&data->tags.Image)) {
    Napi::TypeError::New(env, "Image expected").ThrowAsJavaScriptException();
    return env.Undefined();
  }
  Image *img = Image::Unwrap(This);
  return Napi::String::New(env, img->surface.filename ? img->surface.filename : "");
}

/*
 * Set src path.
 */

void
Image::SetSource(const Napi::CallbackInfo& info){
  Napi::Env env = info.Env();
  Napi::Object This = info.This().As<Napi::Object>();
  InstanceData* data = env.GetInstanceData<InstanceData>();

  if (!This.CheckTypeTag(&data->tags.Image)) {
    Napi::TypeError::New(env, "Image expected").ThrowAsJavaScriptException();
    return;
  }
  Image *img = Image::Unwrap(This);
  cairo_status_t status = CAIRO_STATUS_READ_ERROR;

  Napi::Value value = info[0];

  // url string
  if (value.IsString()) {
    std::string src = value.As<Napi::String>().Utf8Value();
    status = img->surface.load(src);
  // Buffer
  } else if (value.IsBuffer()) {
    uint8_t *buf = value.As<Napi::Buffer<uint8_t>>().Data();
    unsigned len = value.As<Napi::Buffer<uint8_t>>().Length();
    status = img->surface.loadFromBuffer(buf, len);
  }

  if (status) {
    Napi::Value onerrorFn;
    if (This.Get("onerror").UnwrapTo(&onerrorFn) && onerrorFn.IsFunction()) {
      Napi::Error arg;
      if (img->surface.errorInfo.empty()) {
        arg = Napi::Error::New(env, Napi::String::New(env, cairo_status_to_string(status)));
      } else {
        arg = img->surface.errorInfo.toError(env);
      }
      onerrorFn.As<Napi::Function>().Call({ arg.Value() });
    }
  } else {
    img->surface.loaded();
    Napi::Value onloadFn;
    if (This.Get("onload").UnwrapTo(&onloadFn) && onloadFn.IsFunction()) {
      onloadFn.As<Napi::Function>().Call({});
    }
  }
}

