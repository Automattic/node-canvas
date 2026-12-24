/* eslint-env mocha */

'use strict'

/**
 * Module dependencies.
 */
const assert = require('assert')
const assertRejects = require('assert-rejects')
const fs = require('fs')
const path = require('path')
const os = require('os')
const { Blob } = require('node:buffer')
const { URL } = require('node:url')

const { createCanvas, loadImage, Image, FontFace, fonts } = require('../')


const pngCheckers = path.join(__dirname, '/fixtures/checkers.png')
const pngClock = path.join(__dirname, '/fixtures/clock.png')
const jpgChrome = path.join(__dirname, '/fixtures/chrome.jpg')
const jpgFace = path.join(__dirname, '/fixtures/face.jpeg')
const svgTree = path.join(__dirname, '/fixtures/tree.svg')
const bmpDir = path.join(__dirname, '/fixtures/bmp')

function jpegWithDimensions (source, width, height) {
  const jpeg = Buffer.from(source)
  let offset = 2

  while (offset + 3 < jpeg.length) {
    if (jpeg[offset] !== 0xff) break

    const marker = jpeg[offset + 1]
    if (marker === 0xc0) {
      jpeg.writeUInt16BE(height, offset + 5)
      jpeg.writeUInt16BE(width, offset + 7)
      return jpeg
    }

    if (marker === 0xda || marker === 0xd9) break
    offset += jpeg.readUInt16BE(offset + 2) + 2
  }

  throw new Error('JPEG SOF0 marker not found')
}

function assertImageDataEquals (img, data) {
  const ctx = createCanvas(img.width, img.height).getContext('2d')
  ctx.drawImage(img, 0, 0)
  const actualData = ctx.getImageData(0, 0, img.width, img.height).data
  assert.strictEqual(String(actualData), String(data))
}

describe('Image', function () {
  it('ignores unsupported dataMode values', function () {
    const img = new Image()
    img.dataMode = Image.MODE_IMAGE | Image.MODE_MIME
    assert.strictEqual(img.dataMode, Image.MODE_IMAGE | Image.MODE_MIME)

    img.dataMode = 99
    assert.strictEqual(img.dataMode, Image.MODE_IMAGE | Image.MODE_MIME)
  })

  it('Prototype and ctor are well-shaped, don\'t hit asserts on accessors (GH-803)', function () {
    const img = new Image()
    assert.throws(function () { Image.prototype.width }, /invalid argument/i)
    assert(!img.hasOwnProperty('width'))
    assert('width' in img)
    assert(Image.prototype.hasOwnProperty('width'))
  })

  it('Image has class string of `HTMLImageElement`', async function () {
    const img = new Image()
    assert.strictEqual(Object.prototype.toString.call(img), '[object HTMLImageElement]')
  })

  it('loads JPEG image', function () {
    return loadImage(jpgFace).then((img) => {
      assert.strictEqual(img.onerror, null)
      assert.strictEqual(img.onload, null)

      assert.strictEqual(img.src, jpgFace)
      assert.strictEqual(img.width, 485)
      assert.strictEqual(img.height, 401)
      assert.strictEqual(img.complete, true)
    })
  })

  it('loads JPEG data URL', function () {
    const base64Encoded = fs.readFileSync(jpgFace, 'base64')
    const dataURL = `data:image/png;base64,${base64Encoded}`

    return loadImage(dataURL).then((img) => {
      assert.strictEqual(img.onerror, null)
      assert.strictEqual(img.onload, null)

      assert.strictEqual(img.src, dataURL)
      assert.strictEqual(img.width, 485)
      assert.strictEqual(img.height, 401)
      assert.strictEqual(img.complete, true)
    })
  })

  it('loads PNG image', function () {
    return loadImage(pngClock).then((img) => {
      assert.strictEqual(img.onerror, null)
      assert.strictEqual(img.onload, null)

      assert.strictEqual(img.src, pngClock)
      assert.strictEqual(img.width, 320)
      assert.strictEqual(img.height, 320)
      assert.strictEqual(img.complete, true)
    })
  })

  it('loads PNG data URL', function () {
    const base64Encoded = fs.readFileSync(pngClock, 'base64')
    const dataURL = `data:image/png;base64,${base64Encoded}`

    return loadImage(dataURL).then((img) => {
      assert.strictEqual(img.onerror, null)
      assert.strictEqual(img.onload, null)

      assert.strictEqual(img.src, dataURL)
      assert.strictEqual(img.width, 320)
      assert.strictEqual(img.height, 320)
      assert.strictEqual(img.complete, true)
    })
  })

  it('loads PNG object URL', async function () {
    const objectURL = URL.createObjectURL(new Blob([
      fs.readFileSync(pngClock)
    ], { type: 'image/png' }))

    try {
      const img = await loadImage(objectURL)
      assert.strictEqual(img.src, objectURL)
      assert.strictEqual(img.width, 320)
      assert.strictEqual(img.height, 320)

      const canvas = createCanvas(img.width, img.height)
      const ctx = canvas.getContext('2d')
      assert.doesNotThrow(() => ctx.drawImage(img, 0, 0))
    } finally {
      URL.revokeObjectURL(objectURL)
    }
  })

  it('rejects revoked object URLs', async function () {
    const objectURL = URL.createObjectURL(new Blob([
      fs.readFileSync(pngClock)
    ], { type: 'image/png' }))
    URL.revokeObjectURL(objectURL)

    await assert.rejects(loadImage(objectURL), /Invalid object URL/)
  })

  it('detects invalid PNG', function (done) {
    const img = new Image()
    img.onerror = () => {
      assert.strictEqual(img.complete, true)
      done()
    }
    img.src = Buffer.from('89504E470D', 'hex')
  })

  it('propagates exceptions thrown by onload', function () {
    class MyError extends Error {}
    const img = new Image()
    img.onload = () => {
      throw new MyError()
    }
    assert.throws(() => {
      img.src = jpgFace
    }, MyError)
  })

  it('propagates exceptions thrown by onerror', function () {
    class MyError extends Error {}
    const img = new Image()
    img.onerror = () => {
      throw new MyError()
    }
    assert.throws(() => {
      img.src = Buffer.from('', 'hex')
    }, MyError)
  })

  it('loads SVG data URL base64', function () {
    const base64Enc = fs.readFileSync(svgTree, 'base64')
    const dataURL = `data:image/svg+xml;base64,${base64Enc}`
    return loadImage(dataURL).then((img) => {
      assert.strictEqual(img.onerror, null)
      assert.strictEqual(img.onload, null)
      assert.strictEqual(img.width, 200)
      assert.strictEqual(img.height, 200)
      assert.strictEqual(img.complete, true)
    })
  })

  it('loads SVG data URL utf8', function () {
    const utf8Encoded = fs.readFileSync(svgTree, 'utf8')
    const dataURL = `data:image/svg+xml;utf8,${utf8Encoded}`
    return loadImage(dataURL).then((img) => {
      assert.strictEqual(img.onerror, null)
      assert.strictEqual(img.onload, null)
      assert.strictEqual(img.width, 200)
      assert.strictEqual(img.height, 200)
      assert.strictEqual(img.complete, true)
    })
  })

  it('calls Image#onload multiple times', function () {
    return loadImage(pngClock).then((img) => {
      let onloadCalled = 0

      img.onload = () => { onloadCalled += 1 }

      img.src = pngCheckers
      assert.strictEqual(img.src, pngCheckers)
      assert.strictEqual(img.complete, true)
      assert.strictEqual(img.width, 2)
      assert.strictEqual(img.height, 2)

      img.src = pngClock
      assert.strictEqual(img.src, pngClock)
      assert.strictEqual(true, img.complete)
      assert.strictEqual(320, img.width)
      assert.strictEqual(320, img.height)

      assert.strictEqual(onloadCalled, 2)

      onloadCalled = 0
      img.onload = () => { onloadCalled += 1 }

      img.src = pngClock
      assert.strictEqual(onloadCalled, 1)
    })
  })

  it('handles errors', function () {
    return assertRejects(loadImage(`${pngClock}fail`), Error)
  })

  it('returns a nice, coded error for fopen failures', function (done) {
    const img = new Image()
    img.onerror = err => {
      assert.equal(err.message, 'No such file or directory')
      assert.equal(err.path, 'path/to/nothing')
      assert.equal(err.syscall, 'fopen')
      assert.strictEqual(img.complete, true)
      done()
    }
    img.src = 'path/to/nothing'
  })

  it('captures errors from libjpeg', function (done) {
    const img = new Image()
    img.onerror = err => {
      assert.equal(err.message, 'JPEG datastream contains no image')
      assert.strictEqual(img.complete, true)
      done()
    }
    img.src = path.join(__dirname, '/fixtures/159-crash1.jpg')
  })

  it('rejects a JPEG interrupted by another JPEG', async function () {
    const jpeg = fs.readFileSync(jpgChrome)
    const interrupted = Buffer.concat([jpeg.subarray(0, jpeg.length / 2), jpeg])
    // libjpeg gives up after decoding the pixels; the ASan run checks that they're freed
    await assert.rejects(loadImage(interrupted), /two SOI markers/)
  })

  it('rejects JPEGs larger than Cairo supports', function () {
    const source = fs.readFileSync(jpgFace)

    for (const [width, height] of [[32768, 1], [1, 32768]]) {
      const img = new Image()
      let error
      img.onerror = err => { error = err }
      img.src = jpegWithDimensions(source, width, height)

      assert.ok(error)
      assert.match(error.message, /invalid value.*size/i)
      assert.strictEqual(img.width, 0)
      assert.strictEqual(img.height, 0)
    }
  })

  it('calls Image#onerror multiple times', function () {
    return loadImage(pngClock).then((img) => {
      let onloadCalled = 0
      let onerrorCalled = 0

      img.onload = () => { onloadCalled += 1 }
      img.onerror = () => { onerrorCalled += 1 }

      img.src = `${pngClock}s1`
      assert.strictEqual(img.src, `${pngClock}s1`)

      img.src = `${pngClock}s2`
      assert.strictEqual(img.src, `${pngClock}s2`)

      assert.strictEqual(onerrorCalled, 2)

      onerrorCalled = 0
      img.onerror = () => { onerrorCalled += 1 }

      img.src = `${pngClock}s3`
      assert.strictEqual(img.src, `${pngClock}s3`)

      assert.strictEqual(onerrorCalled, 1)
      assert.strictEqual(onloadCalled, 0)
    })
  })

  it('Image#{width,height}', function () {
    return loadImage(pngClock).then((img) => {
      img.src = ''
      assert.strictEqual(img.width, 0)
      assert.strictEqual(img.height, 0)

      img.src = pngClock
      assert.strictEqual(img.width, 320)
      assert.strictEqual(img.height, 320)
    })
  })

  it('Image#src set empty buffer', function () {
    return loadImage(pngClock).then((img) => {
      let onerrorCalled = 0

      img.onerror = () => { onerrorCalled += 1 }

      img.src = Buffer.alloc(0)
      assert.strictEqual(img.width, 0)
      assert.strictEqual(img.height, 0)
      assert.strictEqual(img.complete, true)

      assert.strictEqual(onerrorCalled, 1)
    })
  })

  it('should unbind Image#onload', function () {
    return loadImage(pngClock).then((img) => {
      let onloadCalled = 0

      img.onload = () => { onloadCalled += 1 }

      img.src = pngCheckers
      assert.strictEqual(img.src, pngCheckers)
      assert.strictEqual(img.complete, true)
      assert.strictEqual(img.width, 2)
      assert.strictEqual(img.height, 2)

      assert.strictEqual(onloadCalled, 1)

      onloadCalled = 0
      img.onload = null

      img.src = pngClock
      assert.strictEqual(img.src, pngClock)
      assert.strictEqual(img.complete, true)
      assert.strictEqual(img.width, 320)
      assert.strictEqual(img.height, 320)

      assert.strictEqual(onloadCalled, 0)
    })
  })

  it('should unbind Image#onerror', function () {
    return loadImage(pngClock).then((img) => {
      let onloadCalled = 0
      let onerrorCalled = 0

      img.onload = () => { onloadCalled += 1 }
      img.onerror = () => { onerrorCalled += 1 }

      img.src = `${pngClock}s1`
      assert.strictEqual(img.src, `${pngClock}s1`)

      img.src = `${pngClock}s2`
      assert.strictEqual(img.src, `${pngClock}s2`)

      assert.strictEqual(onerrorCalled, 2)

      onerrorCalled = 0
      img.onerror = null

      img.src = `${pngClock}s3`
      assert.strictEqual(img.src, `${pngClock}s3`)

      assert.strictEqual(onloadCalled, 0)
      assert.strictEqual(onerrorCalled, 0)
    })
  })

  it('does not crash on invalid images', function () {
    function withIncreasedByte (source, index) {
      const copy = source.slice(0)

      copy[index] += 1

      return copy
    }

    const source = fs.readFileSync(jpgChrome)

    const corruptSources = [
      withIncreasedByte(source, 0),
      withIncreasedByte(source, 1),
      withIncreasedByte(source, 1060),
      withIncreasedByte(source, 1061),
      withIncreasedByte(source, 1062),
      withIncreasedByte(source, 1063),
      withIncreasedByte(source, 1064),
      withIncreasedByte(source, 1065),
      withIncreasedByte(source, 1066),
      withIncreasedByte(source, 1067),
      withIncreasedByte(source, 1068),
      withIncreasedByte(source, 1069)
    ]

    return Promise.all(corruptSources.map(src => loadImage(src).catch(() => null)))
  })

  it('does not contain `source` property', function () {
    const keys = Reflect.ownKeys(Image.prototype)
    assert.ok(!keys.includes('source'))
    assert.ok(!keys.includes('getSource'))
    assert.ok(!keys.includes('setSource'))
  })

  it('loadImage doesn\'t crash when you don\'t specify width and height', async function () {
    const svg = `<svg xmlns="http://www.w3.org/2000/svg"><path d="M1,1"/></svg>`
    const img = await loadImage(Buffer.from(svg))
    assert.equal(img.width, 1)
    assert.equal(img.height, 1)
  })

  describe('supports BMP', function () {
    it('parses 1-bit image', function (done) {
      const img = new Image()

      img.onload = () => {
        assert.strictEqual(img.width, 111)
        assert.strictEqual(img.height, 72)
        done()
      }

      img.onerror = err => { throw err }
      img.src = path.join(bmpDir, '1-bit.bmp')
    })

    it('parses 4-bit image', function (done) {
      const img = new Image()

      img.onload = () => {
        assert.strictEqual(img.width, 32)
        assert.strictEqual(img.height, 32)
        done()
      }

      img.onerror = err => { throw err }
      img.src = path.join(bmpDir, '4-bit.bmp')
    })

    it('parses 8-bit image')

    it('parses 24-bit image', function (done) {
      const img = new Image()

      img.onload = () => {
        assert.strictEqual(img.width, 2)
        assert.strictEqual(img.height, 2)

        assertImageDataEquals(img, [
          0, 0, 255, 255,
          0, 255, 0, 255,
          255, 0, 0, 255,
          255, 255, 255, 255
        ])

        done()
      }

      img.onerror = err => { throw err }
      img.src = path.join(bmpDir, '24-bit.bmp')
    })

    it('parses 32-bit image', function (done) {
      const img = new Image()

      img.onload = () => {
        assert.strictEqual(img.width, 4)
        assert.strictEqual(img.height, 2)

        assertImageDataEquals(img, [
          0, 0, 255, 255,
          0, 255, 0, 255,
          255, 0, 0, 255,
          255, 255, 255, 255,
          0, 0, 255, 127,
          0, 255, 0, 127,
          255, 0, 0, 127,
          255, 255, 255, 127
        ])

        done()
      }

      img.onerror = err => { throw err }
      img.src = fs.readFileSync(path.join(bmpDir, '32-bit.bmp')) // Also tests loading from buffer
    })

    it('parses minimal BMP', function (done) {
      const img = new Image()

      img.onload = () => {
        assert.strictEqual(img.width, 1)
        assert.strictEqual(img.height, 1)

        assertImageDataEquals(img, [
          255, 0, 0, 255
        ])

        done()
      }

      img.onerror = err => { throw err }
      img.src = path.join(bmpDir, 'min.bmp')
    })

    it('properly handles negative height', function (done) {
      const img = new Image()

      img.onload = () => {
        assert.strictEqual(img.width, 1)
        assert.strictEqual(img.height, 2)

        assertImageDataEquals(img, [
          255, 0, 0, 255,
          0, 255, 0, 255
        ])

        done()
      }

      img.onerror = err => { throw err }
      img.src = path.join(bmpDir, 'negative-height.bmp')
    })

    it('rejects oversized top-down BMP dimensions', async function () {
      function createBmp(height) {
        const bmp = Buffer.alloc(54)
        bmp.write('BM', 0)
        bmp.writeUInt32LE(bmp.length, 2)
        bmp.writeUInt32LE(54, 10)
        bmp.writeUInt32LE(40, 14)
        bmp.writeInt32LE(4, 18)
        bmp.writeInt32LE(height, 22)
        bmp.writeUInt16LE(1, 26)
        bmp.writeUInt16LE(24, 28)
        return bmp
      }

      for (const height of [-10001, -1073741888, -0x80000000]) {
        await assert.rejects(loadImage(createBmp(height)), /too large image height/)
      }
    })

    it('color palette', function (done) {
      const img = new Image()

      img.onload = () => {
        assert.strictEqual(img.width, 32)
        assert.strictEqual(img.height, 32)
        done()
      }

      img.onerror = err => { throw err }
      img.src = path.join(bmpDir, 'palette.bmp')
    })

    it('V3 header', function (done) {
      const img = new Image()

      img.onload = () => {
        assert.strictEqual(img.width, 256)
        assert.strictEqual(img.height, 192)
        done()
      }

      img.onerror = err => { throw err }
      img.src = path.join(bmpDir, 'v3-header.bmp')
    })

    it('V5 header')

    it('catches BMP errors', function (done) {
      const img = new Image()

      img.onload = () => {
        throw new Error('Invalid image should not be loaded properly')
      }

      img.onerror = err => {
        const msg = 'Error while processing file header - unexpected end of file'
        assert.strictEqual(err.message, msg)
        done()
      }

      img.src = Buffer.from('BM')
    })

    it('BMP bomb', function (done) {
      const img = new Image()

      img.onload = () => {
        throw new Error('Invalid image should not be loaded properly')
      }

      img.onerror = err => {
        if (!err) throw new Error('Expected a error')
        done()
      }

      img.src = path.join(bmpDir, 'bomb.bmp')
    })

    it('rejects when loadImage is called with null', async function () {
        await assert.rejects(
            loadImage(null),
        )
    })

    it('rejects when loadImage is called with undefined', async function () {
        await assert.rejects(
            loadImage(undefined),
        )
    })

    it('rejects when loadImage is called with empty string', async function () {
        await assert.rejects(
            loadImage(''),
        )
    })

    it('rejects a PNG whose chunk length runs past the end of the buffer (GHSA: readPNG OOB read)', async function () {
      const control = await loadImage(pngClock)
      assert.ok(control.width > 0)

      // valid signature + IHDR + a header declaring a 7.9MB chunk with no body
      const zlib = require('zlib')
      const chunk = (type, data) => {
        const len = Buffer.alloc(4); len.writeUInt32BE(data.length)
        const td = Buffer.concat([Buffer.from(type, 'latin1'), data])
        const crc = Buffer.alloc(4); crc.writeUInt32BE(zlib.crc32(td) >>> 0)
        return Buffer.concat([len, td, crc])
      }
      const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(1, 0); ihdr.writeUInt32BE(1, 4); ihdr[8] = 8; ihdr[9] = 6
      const starved = Buffer.alloc(8); starved.writeUInt32BE(7900000); starved.write('zzZz', 4, 'latin1')
      const png = Buffer.concat([Buffer.from('89504e470d0a1a0a', 'hex'), chunk('IHDR', ihdr), starved])
      await assert.rejects(loadImage(png))   // clean error, not a process crash
    })
  })

  it('rejects a JPEG whose EXIF IFD0 offset overflows the reader (GHSA: EXIF OOB read)', async function () {
    // 20-byte JPEG: SOI, APP1 "Exif\0\0", TIFF header, IFD0 offset 0xFFFFFFF3
    const jpg = Buffer.from([
      0xFF, 0xD8, 0xFF, 0xE1, 0x00, 0x10, 0x45, 0x78, 0x69, 0x66, 0x00, 0x00,
      0x49, 0x49, 0x2A, 0x00, 0xF3, 0xFF, 0xFF, 0xFF])
    await assert.rejects(loadImage(jpg))   // clean error, not a process crash
  })

  describe('GIF', function () {
    // https://github.com/Automattic/node-canvas/security/advisories/GHSA-qm5x-j6f2-x44w
    it('iterates an interlaced GIF by number of frame (not canvas) pixels', async function () {
      // This is an interlaced GIF with a screen canvas of 8x8, frame image of 4x4
      const gif = Buffer.from([
        0x47, 0x49, 0x46, 0x38, 0x37, 0x61, 0x08, 0x00, 0x08, 0x00, 0x81, 0x00,
        0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x2c, 0x02, 0x00, 0x02, 0x00, 0x04, 0x00, 0x04, 0x00, 0x40, 0x08,
        0x0d, 0x00, 0x03, 0x08, 0x14, 0x08, 0x00, 0x00, 0x41, 0x83, 0x03, 0x03,
        0x04, 0x04, 0x00, 0x3b
      ])

      const img = await loadImage(gif)
      // No security issues if reached here with ASan
      assertImageDataEquals(img, [
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff
      ])
    })

    // https://github.com/Automattic/node-canvas/security/advisories/GHSA-qm5x-j6f2-x44w
    it('masks indices into the color map', async function () {
      // This is a GIF with a 32 bit color palette and indexes into 40
      const gif = Buffer.from([
        0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00, 0x01, 0x00, 0x84, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0xaa, 0xbb, 0xcc, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x08,
        0x04, 0x00, 0x51, 0x04, 0x04, 0x00, 0x3b
      ])

      const img = await loadImage(gif)
      // No security issues if reached here with ASan
      assertImageDataEquals(img, [170, 187, 204, 255])
    })

    // https://github.com/Automattic/node-canvas/security/advisories/GHSA-j8m2-w8rx-7fqv
    it('guards transparent read color by ByteCount', async function () {
      // This is a GIF with graphics control extension with block size = 1
      const gif = Buffer.from([
        0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x08, 0x00, 0x08, 0x00, 0xf0, 0x00,
        0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0x21, 0xf9, 0x01, 0x01, 0x00,
        0x2c, 0x02, 0x00, 0x02, 0x00, 0x04, 0x00, 0x04, 0x00, 0x40, 0x02, 0x07,
        0x4c, 0x92, 0x24, 0x49, 0x92, 0x24, 0x29, 0x00, 0x3b
      ])

      const img = await loadImage(gif)
      // No security issues if reached here with ASan
      assertImageDataEquals(img, [
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff,
        0x00, 0x00, 0x00, 0xff
      ])
    })
  })

  describe('SVG', function () {
    async function isNotEmpty(svg, width, height) {
      const img = await loadImage(Buffer.from(svg))
      const canvas = createCanvas(width, height)
      const ctx = canvas.getContext('2d')
      ctx.drawImage(img, 0, 0)
      const { data } = ctx.getImageData(0, 0, width, height)
      for (let i = 0; i < data.length; i++) {
        if (data[i] !== 0) return true
      }
      return false
    }

    it('renders <text>', async function () {
      const svg = `
        <svg xmlns="http://www.w3.org/2000/svg" width="200" height="100">
          <text x="10" y="60">Hello</text>
        </svg>
      `
      const notEmpty = await isNotEmpty(svg, 200, 100)
      assert.ok(notEmpty, `expected text pixels, got empty image`)
    })
  })
})
