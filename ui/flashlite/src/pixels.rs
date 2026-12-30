// SPDX-License-Identifier: MIT OR Apache-2.0
/// Copy opaque RGBA pixels into little-endian XRGB8888 with integer scaling.
pub fn rgba_to_xrgb(src: &[u8], width: usize, height: usize, scale: usize, dst: &mut [u8]) {
    assert!(
        scale > 0
            && src.len() == width * height * 4
            && dst.len() == width * height * scale * scale * 4
    );
    for y in 0..height * scale {
        for x in 0..width * scale {
            let s = ((y / scale) * width + x / scale) * 4;
            let d = (y * width * scale + x) * 4;
            let a = src[s + 3] as u16;
            // Composite straight alpha on black; opaque XRGB ignores its high byte.
            dst[d] = (src[s + 2] as u16 * a / 255) as u8;
            dst[d + 1] = (src[s + 1] as u16 * a / 255) as u8;
            dst[d + 2] = (src[s] as u16 * a / 255) as u8;
            dst[d + 3] = 255;
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn conversion_and_upscale() {
        let mut dst = [0; 32];
        rgba_to_xrgb(&[255, 0, 0, 255, 0, 128, 255, 128], 2, 1, 2, &mut dst);
        assert_eq!(
            &dst[0..16],
            &[
                0, 0, 255, 255, 0, 0, 255, 255, 128, 64, 0, 255, 128, 64, 0, 255
            ]
        );
        assert_eq!(&dst[0..16], &dst[16..32]);
    }
}

/// Copy a premultiplied RGBA readback into an XRGB surface, composited over black.
/// Both source and destination can have padded rows; `scale` is integer nearest-neighbour.
pub fn premultiplied_rgba_to_xrgb(
    src: &[u8],
    width: usize,
    height: usize,
    src_stride: usize,
    scale: usize,
    dst: &mut [u8],
    dst_stride: usize,
) {
    assert!(scale > 0 && src_stride >= width * 4 && dst_stride >= width * scale * 4);
    assert!(src.len() >= src_stride * height && dst.len() >= dst_stride * height * scale);
    for y in 0..height * scale {
        let src_row = &src[(y / scale) * src_stride..];
        let dst_row = &mut dst[y * dst_stride..];
        for x in 0..width * scale {
            let s = (x / scale) * 4;
            let d = x * 4;
            dst_row[d..d + 4].copy_from_slice(&[src_row[s + 2], src_row[s + 1], src_row[s], 255]);
        }
    }
}

#[cfg(test)]
mod premultiplied_tests {
    use super::*;
    #[test]
    fn padded_rows_and_scaling() {
        let src = [64, 32, 16, 128, 99, 99, 99, 99];
        let mut dst = [0; 24];
        premultiplied_rgba_to_xrgb(&src, 1, 1, 8, 2, &mut dst, 12);
        assert_eq!(&dst[..8], &[16, 32, 64, 255, 16, 32, 64, 255]);
        assert_eq!(&dst[12..20], &dst[..8]);
        assert_eq!(&dst[8..12], &[0; 4]);
    }
}

/// Premultiplied RGBA to XRGB8888, pixel for pixel (`dst` as long as `src`).
#[inline]
fn convert_row(src: &[u8], dst: &mut [u8]) {
    for (px, s) in dst.chunks_exact_mut(4).zip(src.chunks_exact(4)) {
        px[0] = s[2];
        px[1] = s[1];
        px[2] = s[0];
        px[3] = 255;
    }
}

/// Fit premultiplied readback into an XRGB surface, centering it on black.
pub fn letterbox(
    src: &[u8],
    sw: usize,
    sh: usize,
    stride: usize,
    dst: &mut [u8],
    dw: usize,
    dh: usize,
) {
    assert!(sw > 0 && sh > 0 && dw > 0 && dh > 0 && stride >= sw * 4);
    assert!(src.len() >= stride * sh && dst.len() >= dw * dh * 4);
    if (sw, sh) == (dw, dh) {
        // The renderer already drew at the buffer size: a straight conversion.
        for y in 0..sh {
            convert_row(
                &src[y * stride..y * stride + sw * 4],
                &mut dst[y * dw * 4..(y + 1) * dw * 4],
            );
        }
        return;
    }
    let (w, h) = if dw * sh <= dh * sw {
        (dw, (dw * sh / sw).max(1))
    } else {
        ((dh * sw / sh).max(1), dh)
    };
    let (x0, y0) = ((dw - w) / 2, (dh - h) / 2);
    let row = dw * 4;
    // Bars only: the picture rows overwrite everything between them.
    dst[..y0 * row].fill(0);
    dst[(y0 + h) * row..dw * dh * 4].fill(0);
    // Source byte offset for each output column, computed once per frame (no divisions
    // in the pixel loop; the frame is ~400k pixels on a Cortex-A7).
    let xs: Vec<usize> = (0..w).map(|x| x * sw / w * 4).collect();
    let mut last: Option<(usize, usize)> = None; // (source row, output row) last converted
    for y in 0..h {
        let sy = y * sh / h;
        let d = (y + y0) * row;
        if let Some((ly, ld)) = last
            && ly == sy
        {
            // Nearest-neighbour upscaling repeats rows: copy the converted one.
            dst.copy_within(ld..ld + row, d);
            continue;
        }
        let s = &src[sy * stride..sy * stride + sw * 4];
        let out = &mut dst[d..d + row];
        out[..x0 * 4].fill(0);
        out[(x0 + w) * 4..].fill(0);
        for (px, &sx) in out[x0 * 4..(x0 + w) * 4].chunks_exact_mut(4).zip(&xs) {
            px[0] = s[sx + 2];
            px[1] = s[sx + 1];
            px[2] = s[sx];
            px[3] = 255;
        }
        last = Some((sy, d));
    }
}

#[cfg(test)]
mod letterbox_tests {
    use super::*;
    #[test]
    fn centers_and_scales_padded_premultiplied_pixels() {
        let src = [64, 32, 16, 128, 0, 0, 0, 0];
        let mut dst = [9; 4 * 2 * 4];
        letterbox(&src, 1, 1, 8, &mut dst, 2, 4);
        assert_eq!(&dst[..8], &[0; 8]);
        assert_eq!(&dst[8..16], &[16, 32, 64, 255, 16, 32, 64, 255]);
        assert_eq!(&dst[16..24], &dst[8..16]);
        assert_eq!(&dst[24..], &[0; 8]);
    }

    #[test]
    fn same_size_is_a_plain_conversion() {
        let src: Vec<u8> = (0..3 * 2 * 4 + 8).map(|i| i as u8).collect();
        let (mut a, mut b) = (vec![9; 3 * 2 * 4], vec![7; 3 * 2 * 4]);
        // Rows of 3 pixels padded to 16 bytes.
        letterbox(&src, 3, 2, 16, &mut a, 3, 2);
        premultiplied_rgba_to_xrgb(&src, 3, 2, 16, 1, &mut b, 12);
        assert_eq!(a, b);
    }

    #[test]
    fn pillarbox_clears_side_bars() {
        // 1x2 source into 4x2: 1x scale fits the height, centred with 1.5 px bars.
        let src = [1, 2, 3, 255, 4, 5, 6, 255];
        let mut dst = [9; 4 * 4 * 2];
        letterbox(&src, 1, 2, 4, &mut dst, 4, 2);
        assert_eq!(&dst[..4], &[0; 4]);
        assert_eq!(&dst[4..8], &[3, 2, 1, 255]);
        assert_eq!(&dst[8..16], &[0; 8]);
        assert_eq!(&dst[20..24], &[6, 5, 4, 255]);
    }
}

/// A rectangle (x0, y0, x1, y1) with exclusive ends.
pub type Rect = (u32, u32, u32, u32);

fn rect_empty(r: Rect) -> bool {
    r.0 >= r.2 || r.1 >= r.3
}

/// Smallest rectangle containing both; an empty side is ignored.
pub fn rect_union(a: Rect, b: Rect) -> Rect {
    if rect_empty(a) {
        b
    } else if rect_empty(b) {
        a
    } else {
        (a.0.min(b.0), a.1.min(b.1), a.2.max(b.2), a.3.max(b.3))
    }
}

/// Region of a frame (or buffer) that differs from some reference.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Dirty {
    Clean,
    Rect(Rect),
    Full,
}
impl Dirty {
    /// `None` damage means the whole frame; an empty list or empty rectangles are clean.
    pub fn from_damage(damage: Option<&[Rect]>) -> Self {
        let Some(list) = damage else {
            return Dirty::Full;
        };
        let mut d = Dirty::Clean;
        for &r in list {
            d.add(Dirty::Rect(r));
        }
        d
    }
    pub fn add(&mut self, other: Dirty) {
        *self = match (*self, other) {
            (Dirty::Full, _) | (_, Dirty::Full) => Dirty::Full,
            (d, Dirty::Clean) => d,
            (Dirty::Clean, Dirty::Rect(r)) if rect_empty(r) => Dirty::Clean,
            (Dirty::Clean, d) => d,
            (Dirty::Rect(a), Dirty::Rect(b)) => Dirty::Rect(rect_union(a, b)),
        };
    }
    pub fn is_clean(&self) -> bool {
        *self == Dirty::Clean
    }
}

/// Picture size and offset of `letterbox` (fit + centre).
fn fit(sw: usize, sh: usize, dw: usize, dh: usize) -> (usize, usize, usize, usize) {
    let (w, h) = if dw * sh <= dh * sw {
        (dw, (dw * sh / sw).max(1))
    } else {
        ((dh * sw / sh).max(1), dh)
    };
    (w, h, (dw - w) / 2, (dh - h) / 2)
}

/// Output pixels (in `dw` x `dh` buffer space) of `letterbox` whose nearest-neighbour source
/// pixel lies in the stage rectangle `r`. Output column x samples x * sw / w, so the columns
/// sampling [r0, r1) are exactly [ceil(r0 * w / sw), ceil(r1 * w / sw)); same for rows.
/// Returns (0, 0, 0, 0) when no output pixel samples the rectangle.
pub fn letterbox_rect(sw: usize, sh: usize, dw: usize, dh: usize, r: Rect) -> Rect {
    let (w, h, ox, oy) = fit(sw, sh, dw, dh);
    let (rx0, rx1) = ((r.0 as usize).min(sw), (r.2 as usize).min(sw));
    let (ry0, ry1) = ((r.1 as usize).min(sh), (r.3 as usize).min(sh));
    let (x0, x1) = ((rx0 * w).div_ceil(sw), (rx1 * w).div_ceil(sw));
    let (y0, y1) = ((ry0 * h).div_ceil(sh), (ry1 * h).div_ceil(sh));
    if x0 >= x1 || y0 >= y1 {
        return (0, 0, 0, 0);
    }
    (
        (ox + x0) as u32,
        (oy + y0) as u32,
        (ox + x1) as u32,
        (oy + y1) as u32,
    )
}

/// Like `letterbox`, but only converts the output pixels sampling the stage rectangle `r`
/// (bars are left alone). The written pixels are byte-identical to a full `letterbox`.
/// Returns the written output rectangle (see `letterbox_rect`).
#[allow(clippy::too_many_arguments)]
pub fn letterbox_region(
    src: &[u8],
    sw: usize,
    sh: usize,
    stride: usize,
    dst: &mut [u8],
    dw: usize,
    dh: usize,
    r: Rect,
) -> Rect {
    assert!(sw > 0 && sh > 0 && dw > 0 && dh > 0 && stride >= sw * 4);
    assert!(src.len() >= stride * sh && dst.len() >= dw * dh * 4);
    let out = letterbox_rect(sw, sh, dw, dh, r);
    if rect_empty(out) {
        return out;
    }
    if (sw, sh) == (dw, dh) {
        let (x0, x1) = (out.0 as usize * 4, out.2 as usize * 4);
        for y in out.1 as usize..out.3 as usize {
            convert_row(
                &src[y * stride + x0..y * stride + x1],
                &mut dst[y * dw * 4 + x0..y * dw * 4 + x1],
            );
        }
        return out;
    }
    let (w, h, ox, oy) = fit(sw, sh, dw, dh);
    let (cx0, cy0) = (out.0 as usize - ox, out.1 as usize - oy);
    let (cx1, cy1) = (out.2 as usize - ox, out.3 as usize - oy);
    let row = dw * 4;
    let len = (cx1 - cx0) * 4;
    // Step the source position incrementally (quotient + remainder) instead of dividing
    // per pixel: x * sw / w advances by sw / w plus a carry.
    let (qx0, rx0) = (cx0 * sw / w, cx0 * sw % w);
    let (step_x, rem_x) = (sw / w * 4, sw % w);
    let (step_y, rem_y) = (sh / h, sh % h);
    let (mut sy, mut ry) = (cy0 * sh / h, cy0 * sh % h);
    let mut last: Option<(usize, usize)> = None; // (source row, output offset) last converted
    for y in cy0..cy1 {
        let d = (y + oy) * row + (ox + cx0) * 4;
        match last {
            Some((ly, ld)) if ly == sy => dst.copy_within(ld..ld + len, d),
            _ => {
                let s = &src[sy * stride..sy * stride + sw * 4];
                let (mut sx, mut rx) = (qx0 * 4, rx0);
                for px in dst[d..d + len].chunks_exact_mut(4) {
                    px[0] = s[sx + 2];
                    px[1] = s[sx + 1];
                    px[2] = s[sx];
                    px[3] = 255;
                    sx += step_x;
                    rx += rem_x;
                    if rx >= w {
                        rx -= w;
                        sx += 4;
                    }
                }
                last = Some((sy, d));
            }
        }
        sy += step_y;
        ry += rem_y;
        if ry >= h {
            ry -= h;
            sy += 1;
        }
    }
    out
}

#[cfg(test)]
mod region_tests {
    use super::*;

    fn noise(len: usize, seed: &mut u32) -> Vec<u8> {
        (0..len)
            .map(|_| {
                *seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12345);
                (*seed >> 16) as u8
            })
            .collect()
    }

    fn check(sw: usize, sh: usize, pad: usize, dw: usize, dh: usize, rects: &[Rect]) {
        let stride = sw * 4 + pad;
        let mut seed = (sw * 31 + sh * 7 + dw * 3 + dh) as u32;
        let old = noise(stride * sh, &mut seed);
        for &r in rects {
            let mut new = old.clone();
            for y in (r.1 as usize).min(sh)..(r.3 as usize).min(sh) {
                for x in (r.0 as usize).min(sw)..(r.2 as usize).min(sw) {
                    let v = noise(4, &mut seed);
                    new[y * stride + x * 4..y * stride + x * 4 + 4].copy_from_slice(&v);
                }
            }
            let mut expect = vec![7; dw * dh * 4];
            letterbox(&new, sw, sh, stride, &mut expect, dw, dh);
            let mut got = vec![9; dw * dh * 4];
            letterbox(&old, sw, sh, stride, &mut got, dw, dh);
            let out = letterbox_region(&new, sw, sh, stride, &mut got, dw, dh, r);
            assert!(got == expect, "{sw}x{sh} -> {dw}x{dh}, rect {r:?}");
            // Nothing outside the returned rectangle is touched.
            let mut sentinel = vec![0xa5; dw * dh * 4];
            let out2 = letterbox_region(&new, sw, sh, stride, &mut sentinel, dw, dh, r);
            assert_eq!(out, out2);
            for y in 0..dh {
                for x in 0..dw {
                    let i = (y * dw + x) * 4;
                    let inside = x >= out.0 as usize
                        && x < out.2 as usize
                        && y >= out.1 as usize
                        && y < out.3 as usize;
                    if inside {
                        assert_eq!(&sentinel[i..i + 4], &expect[i..i + 4]);
                    } else {
                        assert_eq!(&sentinel[i..i + 4], &[0xa5; 4], "{x},{y} {r:?}");
                    }
                }
            }
            // Every output pixel that changed lies in the returned rectangle.
            let mut before = vec![0; dw * dh * 4];
            letterbox(&old, sw, sh, stride, &mut before, dw, dh);
            for y in 0..dh {
                for x in 0..dw {
                    let i = (y * dw + x) * 4;
                    if before[i..i + 4] != expect[i..i + 4] {
                        assert!(
                            x >= out.0 as usize
                                && x < out.2 as usize
                                && y >= out.1 as usize
                                && y < out.3 as usize
                        );
                    }
                }
            }
        }
    }

    #[test]
    fn region_matches_full_letterbox() {
        let rects = [
            (0, 0, 1, 1),
            (3, 5, 17, 9),
            (0, 0, 10_000, 10_000),
            (5, 5, 5, 9),
            (238, 398, 240, 400),
            (1, 0, 2, 3),
        ];
        check(240, 400, 0, 480, 854, &rects);
        check(240, 400, 8, 480, 800, &rects);
        check(1, 2, 0, 4, 2, &[(0, 0, 1, 1), (0, 1, 1, 2), (0, 0, 1, 2)]);
        check(7, 5, 4, 23, 11, &rects);
        check(13, 9, 0, 5, 7, &rects); // downscale: some source pixels are never sampled
        check(9, 13, 0, 31, 17, &rects);
        check(240, 427, 0, 480, 854, &rects);
        // Native resolution: 1:1 copies, padded or not.
        check(600, 1068, 0, 600, 1068, &rects);
        check(7, 5, 12, 7, 5, &rects);
    }

    #[test]
    fn dirty_accumulates() {
        let mut d = Dirty::from_damage(Some(&[]));
        assert!(d.is_clean());
        d.add(Dirty::Rect((4, 4, 4, 9)));
        assert!(d.is_clean());
        d.add(Dirty::Rect((1, 2, 3, 4)));
        d.add(Dirty::Rect((5, 0, 6, 3)));
        assert_eq!(d, Dirty::Rect((1, 0, 6, 4)));
        d.add(Dirty::Clean);
        assert_eq!(d, Dirty::Rect((1, 0, 6, 4)));
        d.add(Dirty::Full);
        assert_eq!(d, Dirty::Full);
        assert_eq!(Dirty::from_damage(None), Dirty::Full);
        assert_eq!(
            Dirty::from_damage(Some(&[(0, 0, 2, 2), (3, 3, 4, 4)])),
            Dirty::Rect((0, 0, 4, 4))
        );
    }
}
