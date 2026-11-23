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
