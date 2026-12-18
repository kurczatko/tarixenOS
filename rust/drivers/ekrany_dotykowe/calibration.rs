/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

// Kalibracja dotyku: transformacja afiniczna raw -> ekran.
// Obliczana metodą najmniejszych kwadratów (układ normalny 3x3, Cramer).

pub const NUM_CALIBRATION_POINTS: usize = 5;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct CalibrationMatrix {
    pub a: f32,
    pub b: f32,
    pub c: f32,
    pub d: f32,
    pub e: f32,
    pub f: f32,
}

impl CalibrationMatrix {
    pub const fn identity() -> Self {
        CalibrationMatrix {
            a: 1.0,
            b: 0.0,
            c: 0.0,
            d: 0.0,
            e: 1.0,
            f: 0.0,
        }
    }

    /// x' = a*x + b*y + c, y' = d*x + e*y + f, z zaokragleniem.
    pub fn transform(&self, x: i32, y: i32) -> (i32, i32) {
        let fx = x as f32;
        let fy = y as f32;
        let tx = self.a * fx + self.b * fy + self.c;
        let ty = self.d * fx + self.e * fy + self.f;
        (round_to_i32(tx), round_to_i32(ty))
    }

    /// Odwrotność macierzy afinicznej (3x3 z ostatnim wierszem 0 0 1).
    pub fn invert(&self) -> Option<Self> {
        let det = self.a * self.e - self.b * self.d;
        if abs_f32(det) < 1e-6 {
            return None;
        }
        let inv = 1.0 / det;
        Some(CalibrationMatrix {
            a: self.e * inv,
            b: -self.b * inv,
            c: (self.b * self.f - self.c * self.e) * inv,
            d: -self.d * inv,
            e: self.a * inv,
            f: (self.c * self.d - self.a * self.f) * inv,
        })
    }
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct CalibrationPoint {
    pub raw_x: i32,
    pub raw_y: i32,
    pub screen_x: i32,
    pub screen_y: i32,
}

impl CalibrationPoint {
    pub const fn new() -> Self {
        CalibrationPoint {
            raw_x: 0,
            raw_y: 0,
            screen_x: 0,
            screen_y: 0,
        }
    }
}

#[repr(C)]
pub struct Calibration {
    pub matrix: CalibrationMatrix,
    pub points: [CalibrationPoint; NUM_CALIBRATION_POINTS],
    pub point_count: u8,
    pub calibrated: u8,
    pub screen_width: u32,
    pub screen_height: u32,
}

impl Calibration {
    pub const fn new() -> Self {
        Calibration {
            matrix: CalibrationMatrix::identity(),
            points: [CalibrationPoint::new(); NUM_CALIBRATION_POINTS],
            point_count: 0,
            calibrated: 0,
            screen_width: 0,
            screen_height: 0,
        }
    }

    /// Ustawia punkt `index`. Dozwolone są tylko indeksy 0..=point_count,
    /// żeby nie powstawały dziury z zerowymi punktami. Zmiana punktów
    /// unieważnia poprzednią kalibrację.
    pub fn set_point(&mut self, index: usize, raw_x: i32, raw_y: i32, screen_x: i32, screen_y: i32) -> bool {
        if index >= NUM_CALIBRATION_POINTS || index > self.point_count as usize {
            return false;
        }
        self.points[index] = CalibrationPoint { raw_x, raw_y, screen_x, screen_y };
        if index == self.point_count as usize {
            self.point_count += 1;
        }
        self.calibrated = 0;
        true
    }

    pub fn add_point(&mut self, raw_x: i32, raw_y: i32, screen_x: i32, screen_y: i32) -> bool {
        let index = self.point_count as usize;
        self.set_point(index, raw_x, raw_y, screen_x, screen_y)
    }

    /// Najmniejsze kwadraty: osobno dla X' i Y' rozwiązujemy układ 3x3
    /// z macierzą sum [rx, ry, 1]^T [rx, ry, 1].
    pub fn compute_matrix(&mut self) -> bool {
        let count = self.point_count as usize;
        if count < 3 {
            return false;
        }

        let mut m = [[0f64; 3]; 3];
        let mut rhs_x = [0f64; 3];
        let mut rhs_y = [0f64; 3];
        for p in &self.points[..count] {
            let row = [p.raw_x as f64, p.raw_y as f64, 1.0];
            let sx = p.screen_x as f64;
            let sy = p.screen_y as f64;
            for i in 0..3 {
                for j in 0..3 {
                    m[i][j] += row[i] * row[j];
                }
                rhs_x[i] += row[i] * sx;
                rhs_y[i] += row[i] * sy;
            }
        }

        let (x, y) = match (solve3(&m, rhs_x), solve3(&m, rhs_y)) {
            (Some(x), Some(y)) => (x, y),
            _ => return false,
        };

        self.matrix = CalibrationMatrix {
            a: x[0] as f32,
            b: x[1] as f32,
            c: x[2] as f32,
            d: y[0] as f32,
            e: y[1] as f32,
            f: y[2] as f32,
        };
        self.calibrated = 1;
        true
    }

    pub fn map_to_screen(&self, raw_x: i32, raw_y: i32) -> (i32, i32) {
        self.matrix.transform(raw_x, raw_y)
    }

    pub fn reset(&mut self) {
        self.matrix = CalibrationMatrix::identity();
        self.point_count = 0;
        self.calibrated = 0;
    }
}

fn det3(m: &[[f64; 3]; 3]) -> f64 {
    m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1])
        - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
        + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0])
}

/// Rozwiązuje m * v = r metodą Cramera. None dla (prawie) osobliwej macierzy,
/// np. gdy punkty kalibracji leżą na jednej prostej.
fn solve3(m: &[[f64; 3]; 3], r: [f64; 3]) -> Option<[f64; 3]> {
    let d = det3(m);
    let mut scale = m[0][0];
    if m[1][1] > scale {
        scale = m[1][1];
    }
    if m[2][2] > scale {
        scale = m[2][2];
    }
    if !(scale > 0.0) || abs_f64(d) <= 1e-12 * scale * scale * scale {
        return None;
    }
    let mut out = [0f64; 3];
    for col in 0..3 {
        let mut t = *m;
        for row in 0..3 {
            t[row][col] = r[row];
        }
        out[col] = det3(&t) / d;
    }
    Some(out)
}

/// Zaokrąglenie do najbliższej liczby całkowitej (bez std: brak f32::round).
fn round_to_i32(v: f32) -> i32 {
    if v >= 0.0 {
        (v + 0.5) as i32
    } else {
        (v - 0.5) as i32
    }
}

fn abs_f32(v: f32) -> f32 {
    if v < 0.0 { -v } else { v }
}

fn abs_f64(v: f64) -> f64 {
    if v < 0.0 { -v } else { v }
}