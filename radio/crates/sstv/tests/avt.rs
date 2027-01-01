//! AVT 90: one, two (the first not heard), and three VIS frames.
//! One picture event pair and a single protected countdown in every case.
use sstv::{Decoder, Encoder, Event, Image, Mode, SmallDecoder};

const RATE: u32 = 12_000;
const VIS: usize = 10_920;
const ROWS: u16 = 240;

struct Ramp;
impl Image for Ramp {
    fn line(&mut self, y: usize, rgb: &mut [u8]) {
        for (x, p) in rgb.chunks_exact_mut(3).enumerate() {
            p.copy_from_slice(&[x as u8, y as u8, 92]);
        }
    }
}

fn encode(enc: &mut Encoder, triple: bool) -> Vec<i16> {
    assert!(if triple {
        enc.start_avt90_triple(RATE)
    } else {
        enc.start(Mode::AVT90, RATE)
    });
    let mut pcm = Vec::new();
    while let Some(sample) = enc.next_sample(&mut Ramp) {
        pcm.push(sample);
    }
    assert_eq!(pcm.len(), 1_154_670 + if triple { 2 * VIS } else { 0 });
    pcm
}

#[test]
fn all_prefix_lengths_and_the_next_picture() {
    let mut enc = Encoder::new();
    assert!(!enc.start_avt90_triple(7_999));
    assert!(!enc.start_avt90_triple(48_001));
    let three = encode(&mut enc, true);
    let one = encode(&mut enc, false);
    assert_eq!(three.len() - one.len(), 2 * VIS);
    for start in [0, VIS, 2 * VIS] {
        assert_eq!(&three[start..start + VIS], &one[..VIS]);
    }
    let mut rx = SmallDecoder::new();
    for x in [&three[..], &three[VIS..], &three[2 * VIS..], &one[..]] {
        let (mut starts, mut ends, mut rows) = (0, 0, 0);
        let mut feed = |chunk: &[i16]| {
            rx.push(chunk, |evt| match evt {
                Event::Start(mode) => {
                    assert_eq!(mode, Mode::AVT90);
                    starts += 1;
                }
                Event::Line { y, rgb } => {
                    assert_eq!(starts, 1);
                    assert_eq!(ends, 0);
                    assert_eq!(y, rows);
                    assert_eq!(rgb.len(), 256 * 3);
                    for i in [40, 100, 200] {
                        for (c, wanted) in [i as u8, y as u8, 92].iter().enumerate() {
                            assert!(rgb[3 * i + c].abs_diff(*wanted) < 12);
                        }
                    }
                    rows += 1;
                }
                Event::End => ends += 1,
                Event::Lost => panic!("valid AVT header rejected"),
            })
        };
        for chunk in x.chunks(397) {
            feed(chunk);
        }
        feed(&[0; 1200]);
        assert_eq!((starts, rows, ends), (1, ROWS, 1));
        assert!(!rx.busy());
    }
}

fn rejected(x: &[i16]) {
    let mut rx = Decoder::new();
    let mut events = Vec::new();
    for chunk in x.chunks(121) {
        rx.push(chunk, |event| match event {
            Event::Start(Mode::AVT90) => events.push(1),
            Event::Lost => events.push(2),
            _ => panic!("unexpected mode, picture or duplicate event"),
        });
    }
    assert_eq!(events, vec![1, 2]);
    assert!(!rx.busy());
}

#[test]
fn a_repeat_needs_the_same_mode_and_valid_parity_and_is_bounded() {
    let mut enc = Encoder::new();
    let avt = encode(&mut enc, false);
    let word = &avt[..VIS];
    let mut bad = word.repeat(2);
    // VIS 68 has an even number of ones. Flip its parity bit to one.
    let at = VIS + 7320 + 8 * 360;
    for i in 0..360 {
        bad[at + i] =
            (12000.0 * (std::f64::consts::TAU * 1100.0 * i as f64 / RATE as f64).sin()) as i16;
    }
    bad.extend_from_slice(&[0; 48]);
    rejected(&bad);
    let mut wrong = word.to_vec();
    assert!(enc.start(Mode::PD50, RATE));
    for _ in 0..VIS + 64 {
        wrong.push(enc.next_sample(&mut Ramp).unwrap());
    }
    rejected(&wrong);
    let mut excess = word.repeat(4);
    excess.extend_from_slice(&[0; 4800]);
    rejected(&excess);
    let mut countdown = word.repeat(3);
    countdown.extend_from_slice(&[0; 65_000]);
    rejected(&countdown);
}

#[test]
fn disabled_avt_does_not_accept_a_repeat() {
    let mut rx = SmallDecoder::new();
    rx.set_modes(1 << (Mode::M1.code() - 1));
    let sample = encode(&mut Encoder::new(), true);
    rx.push(&sample[..VIS * 3 + 8000], |_| {
        panic!("disabled AVT started")
    });
    assert!(!rx.busy());
}
