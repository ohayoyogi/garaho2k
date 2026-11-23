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
    dst[..dw * dh * 4].fill(0);
    let (w, h) = if dw * sh <= dh * sw {
        (dw, (dw * sh / sw).max(1))
    } else {
        ((dh * sw / sh).max(1), dh)
    };
    let (x0, y0) = ((dw - w) / 2, (dh - h) / 2);
    for y in 0..h {
        for x in 0..w {
            let s = y * sh / h * stride + x * sw / w * 4;
            let d = ((y + y0) * dw + x + x0) * 4;
            dst[d..d + 4].copy_from_slice(&[src[s + 2], src[s + 1], src[s], 255]);
        }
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
}
