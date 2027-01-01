//! Pure-Rust, zero-WebView native SVG renderer for:
//! 1. LaTeX mathematical expressions (`render_latex_to_svg`) — fractions, roots, superscripts/subscripts,
//!    big operators with stacked limits, matrices/cases, accents, Greek & math symbols.
//! 2. Mermaid flowcharts & sequence diagrams (`render_mermaid_to_svg`) — auto-laid-out vector diagrams.
//!
//! Emits clean SVG 1.1 compatible with Qt 6 `QSvgRenderer` (no `<foreignObject>` or JS required).

use std::collections::{HashMap, HashSet, VecDeque};

fn esc_xml(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for ch in s.chars() {
        match ch {
            '&' => out.push_str("&amp;"),
            '<' => out.push_str("&lt;"),
            '>' => out.push_str("&gt;"),
            '"' => out.push_str("&quot;"),
            '\'' => out.push_str("&#39;"),
            _ => out.push(ch),
        }
    }
    out
}

fn char_width_em(ch: char) -> f32 {
    if ch.is_ascii() {
        match ch {
            'i' | 'l' | 'I' | '!' | '|' | '.' | ',' | ':' | ';' | '\'' => 0.32,
            'f' | 'j' | 'r' | 't' | '(' | ')' | '[' | ']' | '{' | '}' | '/' => 0.42,
            'm' | 'w' | 'M' | 'W' => 0.85,
            ' ' => 0.30,
            'A'..='Z' => 0.68,
            '0'..='9' => 0.56,
            '+' | '-' | '=' | '<' | '>' => 0.72,
            _ => 0.56,
        }
    } else if ('\u{0370}'..='\u{03FF}').contains(&ch) || ('\u{2190}'..='\u{22FF}').contains(&ch) {
        0.68
    } else {
        // CJK / full-width symbols
        1.0
    }
}

fn text_width_px(s: &str, font_size: f32) -> f32 {
    s.chars().map(char_width_em).sum::<f32>() * font_size
}

// ============================================================================
// Part 1: Pure-Rust LaTeX Math -> SVG 1.1 Renderer
// ============================================================================

#[derive(Debug, Clone)]
enum MathNode {
    Seq(Vec<MathNode>),
    Text {
        text: String,
        italic: bool,
        bold: bool,
    },
    Space(f32),
    Frac {
        num: Box<MathNode>,
        den: Box<MathNode>,
    },
    Sqrt {
        rad: Box<MathNode>,
        index: Option<Box<MathNode>>,
    },
    SupSub {
        base: Box<MathNode>,
        sup: Option<Box<MathNode>>,
        sub: Option<Box<MathNode>>,
        stacked: bool,
    },
    Delim {
        left: String,
        right: String,
        inner: Box<MathNode>,
    },
    Matrix {
        left: String,
        right: String,
        rows: Vec<Vec<MathNode>>,
    },
    Accent {
        kind: AccentKind,
        inner: Box<MathNode>,
    },
}

#[derive(Debug, Clone, Copy)]
enum AccentKind {
    Bar,
    Hat,
    Vec,
    Dot,
    Tilde,
}

struct TexParser<'a> {
    chars: Vec<char>,
    pos: usize,
    _marker: std::marker::PhantomData<&'a str>,
}

impl<'a> TexParser<'a> {
    fn new(input: &'a str) -> Self {
        Self {
            chars: input.chars().collect(),
            pos: 0,
            _marker: std::marker::PhantomData,
        }
    }

    fn peek(&self) -> Option<char> {
        self.chars.get(self.pos).copied()
    }

    fn next(&mut self) -> Option<char> {
        let c = self.peek()?;
        self.pos += 1;
        Some(c)
    }

    fn skip_ws(&mut self) {
        while matches!(self.peek(), Some(c) if c.is_whitespace()) {
            self.pos += 1;
        }
    }

    fn starts_with(&self, s: &str) -> bool {
        let pat: Vec<char> = s.chars().collect();
        self.chars[self.pos..].starts_with(&pat)
    }

    fn parse_seq_until(&mut self, stop_brace: bool, stop_right: bool, stop_env: bool) -> MathNode {
        let mut items: Vec<MathNode> = Vec::new();
        while let Some(c) = self.peek() {
            if stop_brace && c == '}' {
                self.pos += 1;
                break;
            }
            if stop_right && self.starts_with("\\right") {
                break;
            }
            if stop_env && (self.starts_with("\\end{") || c == '&' || self.starts_with("\\\\")) {
                break;
            }
            if c.is_whitespace() {
                self.skip_ws();
                continue;
            }
            if let Some(atom) = self.parse_atom_with_scripts() {
                items.push(atom);
            }
        }
        if items.len() == 1 {
            items.pop().unwrap()
        } else {
            MathNode::Seq(items)
        }
    }

    fn parse_atom_with_scripts(&mut self) -> Option<MathNode> {
        let base = self.parse_primary()?;
        let mut sup: Option<Box<MathNode>> = None;
        let mut sub: Option<Box<MathNode>> = None;
        loop {
            self.skip_ws();
            match self.peek() {
                Some('^') => {
                    self.pos += 1;
                    self.skip_ws();
                    if let Some(arg) = self.parse_group_or_atom() {
                        sup = Some(Box::new(arg));
                    }
                }
                Some('_') => {
                    self.pos += 1;
                    self.skip_ws();
                    if let Some(arg) = self.parse_group_or_atom() {
                        sub = Some(Box::new(arg));
                    }
                }
                _ => break,
            }
        }
        if sup.is_some() || sub.is_some() {
            let stacked = matches!(
                &base,
                MathNode::Text { text, .. }
                if matches!(text.as_str(), "∑" | "∏" | "∫" | "∬" | "∮" | "lim" | "max" | "min" | "sup" | "inf" | "⋃" | "⋂")
            );
            Some(MathNode::SupSub {
                base: Box::new(base),
                sup,
                sub,
                stacked,
            })
        } else {
            Some(base)
        }
    }

    fn parse_group_or_atom(&mut self) -> Option<MathNode> {
        self.skip_ws();
        if self.peek() == Some('{') {
            self.pos += 1;
            Some(self.parse_seq_until(true, false, false))
        } else {
            self.parse_primary()
        }
    }

    fn parse_brace_text(&mut self) -> String {
        self.skip_ws();
        if self.peek() != Some('{') {
            return String::new();
        }
        self.pos += 1;
        let mut out = String::new();
        let mut depth = 1usize;
        while let Some(c) = self.next() {
            match c {
                '{' => {
                    depth += 1;
                    out.push(c);
                }
                '}' => {
                    depth -= 1;
                    if depth == 0 {
                        break;
                    }
                    out.push(c);
                }
                _ => out.push(c),
            }
        }
        out
    }

    fn parse_primary(&mut self) -> Option<MathNode> {
        self.skip_ws();
        let c = self.peek()?;
        match c {
            '{' => {
                self.pos += 1;
                Some(self.parse_seq_until(true, false, false))
            }
            '}' => {
                self.pos += 1;
                None
            }
            '\\' => self.parse_command(),
            '+' | '-' | '=' | '<' | '>' | ',' | ';' | ':' | '!' | '?' | '/' | '(' | ')' | '['
            | ']' | '|' => {
                self.pos += 1;
                let s = if c == '-' {
                    "−".to_string()
                } else {
                    c.to_string()
                };
                let spaced = matches!(c, '+' | '-' | '=' | '<' | '>');
                if spaced {
                    Some(MathNode::Seq(vec![
                        MathNode::Space(0.18),
                        MathNode::Text {
                            text: s,
                            italic: false,
                            bold: false,
                        },
                        MathNode::Space(0.18),
                    ]))
                } else {
                    Some(MathNode::Text {
                        text: s,
                        italic: false,
                        bold: false,
                    })
                }
            }
            '0'..='9' => {
                let mut num = String::new();
                while let Some(d) = self.peek() {
                    if d.is_ascii_digit() || d == '.' {
                        num.push(d);
                        self.pos += 1;
                    } else {
                        break;
                    }
                }
                Some(MathNode::Text {
                    text: num,
                    italic: false,
                    bold: false,
                })
            }
            'a'..='z' | 'A'..='Z' => {
                self.pos += 1;
                Some(MathNode::Text {
                    text: c.to_string(),
                    italic: true,
                    bold: false,
                })
            }
            _ => {
                self.pos += 1;
                Some(MathNode::Text {
                    text: c.to_string(),
                    italic: false,
                    bold: false,
                })
            }
        }
    }

    fn read_cmd_name(&mut self) -> String {
        let mut name = String::new();
        while let Some(c) = self.peek() {
            if c.is_ascii_alphabetic() {
                name.push(c);
                self.pos += 1;
            } else {
                break;
            }
        }
        if name.is_empty() {
            if let Some(c) = self.next() {
                name.push(c);
            }
        }
        name
    }

    fn read_delim(&mut self) -> String {
        self.skip_ws();
        match self.peek() {
            Some('.') => {
                self.pos += 1;
                String::new()
            }
            Some('\\') => {
                self.pos += 1;
                let cmd = self.read_cmd_name();
                match cmd.as_str() {
                    "{" => "{".to_string(),
                    "}" => "}".to_string(),
                    "|" | "Vert" => "‖".to_string(),
                    "langle" => "⟨".to_string(),
                    "rangle" => "⟩".to_string(),
                    "lfloor" => "⌊".to_string(),
                    "rfloor" => "⌋".to_string(),
                    "lceil" => "⌈".to_string(),
                    "rceil" => "⌉".to_string(),
                    _ => cmd,
                }
            }
            Some(c) => {
                self.pos += 1;
                c.to_string()
            }
            None => String::new(),
        }
    }

    fn parse_command(&mut self) -> Option<MathNode> {
        self.pos += 1; // skip '\'
        let cmd = self.read_cmd_name();
        match cmd.as_str() {
            "frac" | "dfrac" | "tfrac" => {
                let num = self.parse_group_or_atom().unwrap_or(MathNode::Space(0.2));
                let den = self.parse_group_or_atom().unwrap_or(MathNode::Space(0.2));
                Some(MathNode::Frac {
                    num: Box::new(num),
                    den: Box::new(den),
                })
            }
            "sqrt" => {
                self.skip_ws();
                let index = if self.peek() == Some('[') {
                    self.pos += 1;
                    let mut idx_str = String::new();
                    while let Some(c) = self.next() {
                        if c == ']' {
                            break;
                        }
                        idx_str.push(c);
                    }
                    let mut sub_p = TexParser::new(&idx_str);
                    Some(Box::new(sub_p.parse_seq_until(false, false, false)))
                } else {
                    None
                };
                let rad = self.parse_group_or_atom().unwrap_or(MathNode::Space(0.2));
                Some(MathNode::Sqrt {
                    rad: Box::new(rad),
                    index,
                })
            }
            "left" => {
                let left = self.read_delim();
                let inner = self.parse_seq_until(false, true, false);
                let right = if self.starts_with("\\right") {
                    self.pos += 6;
                    self.read_delim()
                } else {
                    String::new()
                };
                Some(MathNode::Delim {
                    left,
                    right,
                    inner: Box::new(inner),
                })
            }
            "begin" => {
                let env = self.parse_brace_text();
                let (left, right) = match env.as_str() {
                    "pmatrix" => ("(".to_string(), ")".to_string()),
                    "bmatrix" => ("[".to_string(), "]".to_string()),
                    "Bmatrix" => ("{".to_string(), "}".to_string()),
                    "vmatrix" => ("|".to_string(), "|".to_string()),
                    "Vmatrix" => ("‖".to_string(), "‖".to_string()),
                    "cases" => ("{".to_string(), String::new()),
                    _ => (String::new(), String::new()),
                };
                let mut rows: Vec<Vec<MathNode>> = Vec::new();
                let mut cur_row: Vec<MathNode> = Vec::new();
                loop {
                    let cell = self.parse_seq_until(false, false, true);
                    cur_row.push(cell);
                    if self.starts_with("\\end{") {
                        self.pos += 4; // skip \end
                        let _ = self.parse_brace_text();
                        break;
                    } else if self.peek() == Some('&') {
                        self.pos += 1;
                    } else if self.starts_with("\\\\") {
                        self.pos += 2;
                        rows.push(std::mem::take(&mut cur_row));
                    } else {
                        break;
                    }
                }
                if !cur_row.is_empty() {
                    rows.push(cur_row);
                }
                Some(MathNode::Matrix { left, right, rows })
            }
            "text" | "textrm" | "mathrm" | "operatorname" => {
                let t = self.parse_brace_text();
                Some(MathNode::Text {
                    text: t,
                    italic: false,
                    bold: false,
                })
            }
            "mathbf" | "textbf" | "boldsymbol" => {
                let t = self.parse_brace_text();
                Some(MathNode::Text {
                    text: t,
                    italic: false,
                    bold: true,
                })
            }
            "mathbb" => {
                let t = self.parse_brace_text();
                let mapped: String = t
                    .chars()
                    .map(|c| match c {
                        'R' => 'ℝ',
                        'N' => 'ℕ',
                        'Z' => 'ℤ',
                        'Q' => 'ℚ',
                        'C' => 'ℂ',
                        'E' => '𝔼',
                        'P' => 'ℙ',
                        _ => c,
                    })
                    .collect();
                Some(MathNode::Text {
                    text: mapped,
                    italic: false,
                    bold: false,
                })
            }
            "bar" | "overline" => {
                let inner = self.parse_group_or_atom().unwrap_or(MathNode::Space(0.2));
                Some(MathNode::Accent {
                    kind: AccentKind::Bar,
                    inner: Box::new(inner),
                })
            }
            "hat" | "widehat" => {
                let inner = self.parse_group_or_atom().unwrap_or(MathNode::Space(0.2));
                Some(MathNode::Accent {
                    kind: AccentKind::Hat,
                    inner: Box::new(inner),
                })
            }
            "vec" | "overrightarrow" => {
                let inner = self.parse_group_or_atom().unwrap_or(MathNode::Space(0.2));
                Some(MathNode::Accent {
                    kind: AccentKind::Vec,
                    inner: Box::new(inner),
                })
            }
            "dot" => {
                let inner = self.parse_group_or_atom().unwrap_or(MathNode::Space(0.2));
                Some(MathNode::Accent {
                    kind: AccentKind::Dot,
                    inner: Box::new(inner),
                })
            }
            "tilde" | "widetilde" => {
                let inner = self.parse_group_or_atom().unwrap_or(MathNode::Space(0.2));
                Some(MathNode::Accent {
                    kind: AccentKind::Tilde,
                    inner: Box::new(inner),
                })
            }
            "," => Some(MathNode::Space(0.18)),
            ";" | ":" | " " => Some(MathNode::Space(0.28)),
            "quad" => Some(MathNode::Space(0.9)),
            "qquad" => Some(MathNode::Space(1.6)),
            "!" => Some(MathNode::Space(0.0)),
            "{" => Some(MathNode::Text {
                text: "{".to_string(),
                italic: false,
                bold: false,
            }),
            "}" => Some(MathNode::Text {
                text: "}".to_string(),
                italic: false,
                bold: false,
            }),
            "%" | "$" | "#" | "&" | "_" => Some(MathNode::Text {
                text: cmd,
                italic: false,
                bold: false,
            }),
            "limits" | "nolimits" | "displaystyle" | "textstyle" | "scriptstyle" | "big"
            | "Big" | "bigg" | "Bigg" => None,
            _ => {
                if let Some((sym, spaced, upright)) = latex_symbol(&cmd) {
                    let node = MathNode::Text {
                        text: sym.to_string(),
                        italic: !upright,
                        bold: false,
                    };
                    if spaced {
                        Some(MathNode::Seq(vec![
                            MathNode::Space(0.18),
                            node,
                            MathNode::Space(0.18),
                        ]))
                    } else {
                        Some(node)
                    }
                } else {
                    Some(MathNode::Text {
                        text: cmd,
                        italic: false,
                        bold: false,
                    })
                }
            }
        }
    }
}

/// Maps LaTeX command names to `(unicode, is_binary_or_relation_spaced, is_upright)`.
fn latex_symbol(cmd: &str) -> Option<(&'static str, bool, bool)> {
    Some(match cmd {
        // Greek lowercase (italic)
        "alpha" => ("α", false, false),
        "beta" => ("β", false, false),
        "gamma" => ("γ", false, false),
        "delta" => ("δ", false, false),
        "epsilon" | "varepsilon" => ("ε", false, false),
        "zeta" => ("ζ", false, false),
        "eta" => ("η", false, false),
        "theta" | "vartheta" => ("θ", false, false),
        "iota" => ("ι", false, false),
        "kappa" => ("κ", false, false),
        "lambda" => ("λ", false, false),
        "mu" => ("μ", false, false),
        "nu" => ("ν", false, false),
        "xi" => ("ξ", false, false),
        "pi" | "varpi" => ("π", false, false),
        "rho" | "varrho" => ("ρ", false, false),
        "sigma" | "varsigma" => ("σ", false, false),
        "tau" => ("τ", false, false),
        "upsilon" => ("υ", false, false),
        "phi" | "varphi" => ("φ", false, false),
        "chi" => ("χ", false, false),
        "psi" => ("ψ", false, false),
        "omega" => ("ω", false, false),
        // Greek uppercase (upright)
        "Gamma" => ("Γ", false, true),
        "Delta" => ("Δ", false, true),
        "Theta" => ("Θ", false, true),
        "Lambda" => ("Λ", false, true),
        "Xi" => ("Ξ", false, true),
        "Pi" => ("Π", false, true),
        "Sigma" => ("Σ", false, true),
        "Phi" => ("Φ", false, true),
        "Psi" => ("Ψ", false, true),
        "Omega" => ("Ω", false, true),
        // Big operators & functions
        "sum" => ("∑", false, true),
        "prod" => ("∏", false, true),
        "int" => ("∫", false, true),
        "iint" => ("∬", false, true),
        "oint" => ("∮", false, true),
        "bigcup" => ("⋃", false, true),
        "bigcap" => ("⋂", false, true),
        "lim" => ("lim", false, true),
        "sin" => ("sin", false, true),
        "cos" => ("cos", false, true),
        "tan" => ("tan", false, true),
        "cot" => ("cot", false, true),
        "sec" => ("sec", false, true),
        "csc" => ("csc", false, true),
        "arcsin" => ("arcsin", false, true),
        "arccos" => ("arccos", false, true),
        "arctan" => ("arctan", false, true),
        "sinh" => ("sinh", false, true),
        "cosh" => ("cosh", false, true),
        "tanh" => ("tanh", false, true),
        "log" => ("log", false, true),
        "ln" => ("ln", false, true),
        "exp" => ("exp", false, true),
        "det" => ("det", false, true),
        "max" => ("max", false, true),
        "min" => ("min", false, true),
        "sup" => ("sup", false, true),
        "inf" => ("inf", false, true),
        "arg" => ("arg", false, true),
        "deg" => ("deg", false, true),
        "mod" | "bmod" => ("mod", true, true),
        // Binary operators & relations
        "pm" => ("±", true, true),
        "mp" => ("∓", true, true),
        "times" => ("×", true, true),
        "div" => ("÷", true, true),
        "cdot" => ("·", true, true),
        "ast" => ("∗", true, true),
        "circ" => ("∘", true, true),
        "oplus" => ("⊕", true, true),
        "otimes" => ("⊗", true, true),
        "leq" | "le" => ("≤", true, true),
        "geq" | "ge" => ("≥", true, true),
        "neq" | "ne" => ("≠", true, true),
        "approx" => ("≈", true, true),
        "equiv" => ("≡", true, true),
        "sim" => ("∼", true, true),
        "simeq" => ("≃", true, true),
        "cong" => ("≅", true, true),
        "propto" => ("∝", true, true),
        "in" => ("∈", true, true),
        "notin" => ("∉", true, true),
        "subset" => ("⊂", true, true),
        "subseteq" => ("⊆", true, true),
        "supset" => ("⊃", true, true),
        "supseteq" => ("⊇", true, true),
        "cup" => ("∪", true, true),
        "cap" => ("∩", true, true),
        "setminus" => ("∖", true, true),
        "emptyset" | "varnothing" => ("∅", false, true),
        "forall" => ("∀", false, true),
        "exists" => ("∃", false, true),
        "neg" | "lnot" => ("¬", false, true),
        "land" | "wedge" => ("∧", true, true),
        "lor" | "vee" => ("∨", true, true),
        "infty" => ("∞", false, true),
        "partial" => ("∂", false, true),
        "nabla" => ("∇", false, true),
        "angle" => ("∠", false, true),
        "perp" => ("⊥", true, true),
        "parallel" => ("∥", true, true),
        "therefore" => ("∴", true, true),
        "because" => ("∵", true, true),
        "cdots" => ("⋯", false, true),
        "ldots" | "dots" => ("…", false, true),
        "vdots" => ("⋮", false, true),
        "ddots" => ("⋱", false, true),
        "rightarrow" | "to" => ("→", true, true),
        "leftarrow" | "gets" => ("←", true, true),
        "leftrightarrow" => ("↔", true, true),
        "Rightarrow" | "implies" => ("⇒", true, true),
        "Leftarrow" => ("⇐", true, true),
        "Leftrightarrow" | "iff" => ("⇔", true, true),
        "mapsto" => ("↦", true, true),
        "uparrow" => ("↑", false, true),
        "downarrow" => ("↓", false, true),
        "prime" => ("′", false, true),
        "hbar" => ("ℏ", false, false),
        "ell" => ("ℓ", false, false),
        "Re" => ("ℜ", false, true),
        "Im" => ("ℑ", false, true),
        _ => return None,
    })
}

#[derive(Debug, Clone, Copy)]
struct BoxMetrics {
    w: f32,
    ascent: f32,
    descent: f32,
}

impl BoxMetrics {
    fn h(self) -> f32 {
        self.ascent + self.descent
    }
}

fn measure_node(node: &MathNode, font_size: f32, display: bool) -> BoxMetrics {
    match node {
        MathNode::Space(em) => BoxMetrics {
            w: em * font_size,
            ascent: 0.0,
            descent: 0.0,
        },
        MathNode::Text { text, .. } => {
            let big_scale = if display
                && matches!(text.as_str(), "∑" | "∏" | "∫" | "∬" | "∮" | "⋃" | "⋂")
            {
                1.48
            } else {
                1.0
            };
            let fs = font_size * big_scale;
            BoxMetrics {
                w: text_width_px(text, fs),
                ascent: fs * 0.78,
                descent: fs * 0.24,
            }
        }
        MathNode::Seq(items) => {
            let mut w = 0.0f32;
            let mut asc = font_size * 0.72;
            let mut desc = font_size * 0.22;
            for it in items {
                let m = measure_node(it, font_size, display);
                w += m.w;
                asc = asc.max(m.ascent);
                desc = desc.max(m.descent);
            }
            BoxMetrics {
                w,
                ascent: asc,
                descent: desc,
            }
        }
        MathNode::Frac { num, den } => {
            let sub_fs = (font_size * if display { 0.86 } else { 0.74 }).max(9.0);
            let nm = measure_node(num, sub_fs, false);
            let dm = measure_node(den, sub_fs, false);
            let pad_x = font_size * 0.22;
            let axis = font_size * 0.28;
            let gap = font_size * 0.14;
            let w = nm.w.max(dm.w) + pad_x * 2.0;
            let ascent = axis + gap + nm.h();
            let descent = (gap + dm.h() - axis).max(dm.descent + font_size * 0.15);
            BoxMetrics { w, ascent, descent }
        }
        MathNode::Sqrt { rad, index } => {
            let rm = measure_node(rad, font_size, display);
            let hook_w = font_size * 0.62;
            let idx_w = if let Some(ix) = index {
                measure_node(ix, (font_size * 0.62).max(8.0), false).w
            } else {
                0.0
            };
            let pad_top = font_size * 0.20;
            BoxMetrics {
                w: idx_w + hook_w + rm.w + font_size * 0.14,
                ascent: rm.ascent + pad_top,
                descent: rm.descent + font_size * 0.06,
            }
        }
        MathNode::SupSub {
            base,
            sup,
            sub,
            stacked,
        } => {
            let bm = measure_node(base, font_size, display);
            let s_fs = (font_size * 0.68).max(8.5);
            let sup_m = sup.as_ref().map(|s| measure_node(s, s_fs, false));
            let sub_m = sub.as_ref().map(|s| measure_node(s, s_fs, false));
            if *stacked && display {
                let w =
                    bm.w.max(sup_m.map_or(0.0, |m| m.w))
                        .max(sub_m.map_or(0.0, |m| m.w));
                let ascent = bm.ascent + sup_m.map_or(0.0, |m| m.h() + font_size * 0.10);
                let descent = bm.descent + sub_m.map_or(0.0, |m| m.h() + font_size * 0.10);
                BoxMetrics { w, ascent, descent }
            } else {
                let extra_w = sup_m.map_or(0.0, |m| m.w).max(sub_m.map_or(0.0, |m| m.w));
                let sup_shift = font_size * 0.42;
                let sub_shift = font_size * 0.26;
                let ascent = bm.ascent.max(sup_m.map_or(0.0, |m| sup_shift + m.ascent));
                let descent = bm.descent.max(sub_m.map_or(0.0, |m| sub_shift + m.descent));
                BoxMetrics {
                    w: bm.w + extra_w + font_size * 0.06,
                    ascent,
                    descent,
                }
            }
        }
        MathNode::Delim { left, right, inner } => {
            let im = measure_node(inner, font_size, display);
            let lw = if left.is_empty() {
                0.0
            } else {
                font_size * 0.44
            };
            let rw = if right.is_empty() {
                0.0
            } else {
                font_size * 0.44
            };
            BoxMetrics {
                w: lw + im.w + rw,
                ascent: im.ascent + font_size * 0.06,
                descent: im.descent + font_size * 0.06,
            }
        }
        MathNode::Matrix { left, right, rows } => {
            let cell_fs = (font_size * 0.90).max(10.0);
            let cols = rows.iter().map(Vec::len).max().unwrap_or(0);
            let mut col_w = vec![0.0f32; cols];
            let mut total_h = 0.0f32;
            let row_gap = font_size * 0.30;
            let col_gap = font_size * 0.72;
            for (r_idx, row) in rows.iter().enumerate() {
                let mut row_h = cell_fs * 1.1;
                for (c_idx, cell) in row.iter().enumerate() {
                    let m = measure_node(cell, cell_fs, false);
                    col_w[c_idx] = col_w[c_idx].max(m.w);
                    row_h = row_h.max(m.h());
                }
                total_h += row_h;
                if r_idx + 1 < rows.len() {
                    total_h += row_gap;
                }
            }
            let inner_w: f32 = col_w.iter().sum::<f32>() + col_gap * cols.saturating_sub(1) as f32;
            let lw = if left.is_empty() {
                0.0
            } else {
                font_size * 0.56
            };
            let rw = if right.is_empty() {
                0.0
            } else {
                font_size * 0.56
            };
            let half = total_h * 0.5;
            BoxMetrics {
                w: lw + inner_w + rw + font_size * 0.20,
                ascent: half + font_size * 0.28,
                descent: (half - font_size * 0.28).max(font_size * 0.24),
            }
        }
        MathNode::Accent { inner, .. } => {
            let im = measure_node(inner, font_size, display);
            BoxMetrics {
                w: im.w,
                ascent: im.ascent + font_size * 0.28,
                descent: im.descent,
            }
        }
    }
}

fn draw_delim_svg(out: &mut String, delim: &str, x: f32, top_y: f32, bot_y: f32, w: f32, fg: &str) {
    if delim.is_empty() {
        return;
    }
    let h = (bot_y - top_y).max(10.0);
    let mid_y = (top_y + bot_y) * 0.5;
    let sw = (h * 0.045).clamp(1.1, 2.0);
    match delim {
        "(" => {
            let x_r = x + w * 0.78;
            let x_l = x + w * 0.22;
            out.push_str(&format!(
                "<path d=\"M {x_r:.1} {top_y:.1} Q {x_l:.1} {mid_y:.1} {x_r:.1} {bot_y:.1}\" fill=\"none\" stroke=\"{fg}\" stroke-width=\"{sw:.2}\" stroke-linecap=\"round\"/>"
            ));
        }
        ")" => {
            let x_l = x + w * 0.22;
            let x_r = x + w * 0.78;
            out.push_str(&format!(
                "<path d=\"M {x_l:.1} {top_y:.1} Q {x_r:.1} {mid_y:.1} {x_l:.1} {bot_y:.1}\" fill=\"none\" stroke=\"{fg}\" stroke-width=\"{sw:.2}\" stroke-linecap=\"round\"/>"
            ));
        }
        "[" => {
            let x_l = x + w * 0.30;
            let x_r = x + w * 0.85;
            out.push_str(&format!(
                "<path d=\"M {x_r:.1} {top_y:.1} L {x_l:.1} {top_y:.1} L {x_l:.1} {bot_y:.1} L {x_r:.1} {bot_y:.1}\" fill=\"none\" stroke=\"{fg}\" stroke-width=\"{sw:.2}\"/>"
            ));
        }
        "]" => {
            let x_l = x + w * 0.15;
            let x_r = x + w * 0.70;
            out.push_str(&format!(
                "<path d=\"M {x_l:.1} {top_y:.1} L {x_r:.1} {top_y:.1} L {x_r:.1} {bot_y:.1} L {x_l:.1} {bot_y:.1}\" fill=\"none\" stroke=\"{fg}\" stroke-width=\"{sw:.2}\"/>"
            ));
        }
        "{" => {
            let x_r = x + w * 0.85;
            let x_m = x + w * 0.45;
            let x_l = x + w * 0.12;
            let q1 = top_y + h * 0.25;
            let q3 = top_y + h * 0.75;
            out.push_str(&format!(
                "<path d=\"M {x_r:.1} {top_y:.1} Q {x_m:.1} {top_y:.1} {x_m:.1} {q1:.1} Q {x_m:.1} {mid_y:.1} {x_l:.1} {mid_y:.1} Q {x_m:.1} {mid_y:.1} {x_m:.1} {q3:.1} Q {x_m:.1} {bot_y:.1} {x_r:.1} {bot_y:.1}\" fill=\"none\" stroke=\"{fg}\" stroke-width=\"{sw:.2}\" stroke-linecap=\"round\"/>"
            ));
        }
        "}" => {
            let x_l = x + w * 0.15;
            let x_m = x + w * 0.55;
            let x_r = x + w * 0.88;
            let q1 = top_y + h * 0.25;
            let q3 = top_y + h * 0.75;
            out.push_str(&format!(
                "<path d=\"M {x_l:.1} {top_y:.1} Q {x_m:.1} {top_y:.1} {x_m:.1} {q1:.1} Q {x_m:.1} {mid_y:.1} {x_r:.1} {mid_y:.1} Q {x_m:.1} {mid_y:.1} {x_m:.1} {q3:.1} Q {x_m:.1} {bot_y:.1} {x_l:.1} {bot_y:.1}\" fill=\"none\" stroke=\"{fg}\" stroke-width=\"{sw:.2}\" stroke-linecap=\"round\"/>"
            ));
        }
        "|" => {
            let xm = x + w * 0.5;
            out.push_str(&format!(
                "<line x1=\"{xm:.1}\" y1=\"{top_y:.1}\" x2=\"{xm:.1}\" y2=\"{bot_y:.1}\" stroke=\"{fg}\" stroke-width=\"{sw:.2}\"/>"
            ));
        }
        "‖" => {
            let x1 = x + w * 0.34;
            let x2 = x + w * 0.66;
            out.push_str(&format!(
                "<line x1=\"{x1:.1}\" y1=\"{top_y:.1}\" x2=\"{x1:.1}\" y2=\"{bot_y:.1}\" stroke=\"{fg}\" stroke-width=\"{sw:.2}\"/><line x1=\"{x2:.1}\" y1=\"{top_y:.1}\" x2=\"{x2:.1}\" y2=\"{bot_y:.1}\" stroke=\"{fg}\" stroke-width=\"{sw:.2}\"/>"
            ));
        }
        _ => {
            out.push_str(&format!(
                "<text x=\"{:.1}\" y=\"{:.1}\" fill=\"{fg}\" font-size=\"{:.1}\" font-family=\"Cambria Math, STIX Two Math, Georgia, serif\">{}</text>",
                x,
                mid_y + h * 0.25,
                (h * 0.7).clamp(12.0, 28.0),
                esc_xml(delim)
            ));
        }
    }
}

fn render_node_svg(
    out: &mut String,
    node: &MathNode,
    x: f32,
    baseline_y: f32,
    font_size: f32,
    display: bool,
    fg: &str,
) {
    match node {
        MathNode::Space(_) => {}
        MathNode::Text { text, italic, bold } => {
            let big_scale = if display
                && matches!(text.as_str(), "∑" | "∏" | "∫" | "∬" | "∮" | "⋃" | "⋂")
            {
                1.48
            } else {
                1.0
            };
            let fs = font_size * big_scale;
            let y_adj = if big_scale > 1.0 {
                baseline_y + font_size * 0.14
            } else {
                baseline_y
            };
            let style = if *italic {
                " font-style=\"italic\""
            } else {
                ""
            };
            let weight = if *bold { " font-weight=\"bold\"" } else { "" };
            out.push_str(&format!(
                "<text x=\"{x:.1}\" y=\"{y_adj:.1}\" fill=\"{fg}\" font-size=\"{fs:.1}\" font-family=\"Cambria Math, STIX Two Math, Times New Roman, Georgia, serif\"{style}{weight}>{}</text>",
                esc_xml(text)
            ));
        }
        MathNode::Seq(items) => {
            let mut cx = x;
            for it in items {
                let m = measure_node(it, font_size, display);
                render_node_svg(out, it, cx, baseline_y, font_size, display, fg);
                cx += m.w;
            }
        }
        MathNode::Frac { num, den } => {
            let m = measure_node(node, font_size, display);
            let sub_fs = (font_size * if display { 0.86 } else { 0.74 }).max(9.0);
            let nm = measure_node(num, sub_fs, false);
            let dm = measure_node(den, sub_fs, false);
            let axis_y = baseline_y - font_size * 0.28;
            let gap = font_size * 0.14;

            let num_x = x + (m.w - nm.w) * 0.5;
            let num_base = axis_y - gap - nm.descent;
            render_node_svg(out, num, num_x, num_base, sub_fs, false, fg);

            let bar_pad = font_size * 0.08;
            out.push_str(&format!(
                "<line x1=\"{:.1}\" y1=\"{axis_y:.1}\" x2=\"{:.1}\" y2=\"{axis_y:.1}\" stroke=\"{fg}\" stroke-width=\"1.15\"/>",
                x + bar_pad,
                x + m.w - bar_pad
            ));

            let den_x = x + (m.w - dm.w) * 0.5;
            let den_base = axis_y + gap + dm.ascent;
            render_node_svg(out, den, den_x, den_base, sub_fs, false, fg);
        }
        MathNode::Sqrt { rad, index } => {
            let rm = measure_node(rad, font_size, display);
            let hook_w = font_size * 0.62;
            let idx_fs = (font_size * 0.62).max(8.0);
            let idx_w = if let Some(ix) = index {
                let im = measure_node(ix, idx_fs, false);
                render_node_svg(out, ix, x, baseline_y - rm.ascent * 0.45, idx_fs, false, fg);
                im.w
            } else {
                0.0
            };

            let sx = x + idx_w;
            let top_y = baseline_y - rm.ascent - font_size * 0.14;
            let bot_y = baseline_y + rm.descent + font_size * 0.02;
            let mid_y = (top_y + bot_y) * 0.56;
            let rad_x = sx + hook_w;
            let end_x = rad_x + rm.w + font_size * 0.10;

            out.push_str(&format!(
                "<path d=\"M {:.1} {:.1} L {:.1} {:.1} L {:.1} {:.1} L {:.1} {:.1} L {:.1} {:.1}\" fill=\"none\" stroke=\"{fg}\" stroke-width=\"1.2\" stroke-linejoin=\"round\" stroke-linecap=\"round\"/>",
                sx + hook_w * 0.08,
                mid_y,
                sx + hook_w * 0.28,
                mid_y,
                sx + hook_w * 0.52,
                bot_y,
                rad_x - font_size * 0.05,
                top_y,
                end_x,
                top_y
            ));
            render_node_svg(out, rad, rad_x, baseline_y, font_size, display, fg);
        }
        MathNode::SupSub {
            base,
            sup,
            sub,
            stacked,
        } => {
            let bm = measure_node(base, font_size, display);
            let s_fs = (font_size * 0.68).max(8.5);
            let sup_m = sup.as_ref().map(|s| measure_node(s, s_fs, false));
            let sub_m = sub.as_ref().map(|s| measure_node(s, s_fs, false));
            if *stacked && display {
                let total_w =
                    bm.w.max(sup_m.map_or(0.0, |m| m.w))
                        .max(sub_m.map_or(0.0, |m| m.w));
                let bx = x + (total_w - bm.w) * 0.5;
                render_node_svg(out, base, bx, baseline_y, font_size, display, fg);
                if let (Some(s), Some(sm)) = (sup, sup_m) {
                    let sx = x + (total_w - sm.w) * 0.5;
                    let sy = baseline_y - bm.ascent - font_size * 0.08 - sm.descent;
                    render_node_svg(out, s, sx, sy, s_fs, false, fg);
                }
                if let (Some(s), Some(sm)) = (sub, sub_m) {
                    let sx = x + (total_w - sm.w) * 0.5;
                    let sy = baseline_y + bm.descent + font_size * 0.08 + sm.ascent;
                    render_node_svg(out, s, sx, sy, s_fs, false, fg);
                }
            } else {
                render_node_svg(out, base, x, baseline_y, font_size, display, fg);
                let sx = x + bm.w + font_size * 0.03;
                if let Some(s) = sup {
                    render_node_svg(out, s, sx, baseline_y - font_size * 0.42, s_fs, false, fg);
                }
                if let Some(s) = sub {
                    render_node_svg(out, s, sx, baseline_y + font_size * 0.26, s_fs, false, fg);
                }
            }
        }
        MathNode::Delim { left, right, inner } => {
            let im = measure_node(inner, font_size, display);
            let lw = if left.is_empty() {
                0.0
            } else {
                font_size * 0.44
            };
            let rw = if right.is_empty() {
                0.0
            } else {
                font_size * 0.44
            };
            let top_y = baseline_y - im.ascent - font_size * 0.04;
            let bot_y = baseline_y + im.descent + font_size * 0.04;
            draw_delim_svg(out, left, x, top_y, bot_y, lw, fg);
            render_node_svg(out, inner, x + lw, baseline_y, font_size, display, fg);
            draw_delim_svg(out, right, x + lw + im.w, top_y, bot_y, rw, fg);
        }
        MathNode::Matrix { left, right, rows } => {
            let m = measure_node(node, font_size, display);
            let cell_fs = (font_size * 0.90).max(10.0);
            let cols = rows.iter().map(Vec::len).max().unwrap_or(0);
            let mut col_w = vec![0.0f32; cols];
            let mut row_asc = vec![cell_fs * 0.78; rows.len()];
            let mut row_desc = vec![cell_fs * 0.28; rows.len()];
            let row_gap = font_size * 0.30;
            let col_gap = font_size * 0.72;

            for (r_idx, row) in rows.iter().enumerate() {
                for (c_idx, cell) in row.iter().enumerate() {
                    let cm = measure_node(cell, cell_fs, false);
                    col_w[c_idx] = col_w[c_idx].max(cm.w);
                    row_asc[r_idx] = row_asc[r_idx].max(cm.ascent);
                    row_desc[r_idx] = row_desc[r_idx].max(cm.descent);
                }
            }
            let total_h: f32 = (0..rows.len())
                .map(|r| row_asc[r] + row_desc[r])
                .sum::<f32>()
                + row_gap * rows.len().saturating_sub(1) as f32;
            let top_y = baseline_y - font_size * 0.28 - total_h * 0.5;
            let bot_y = top_y + total_h;
            let lw = if left.is_empty() {
                0.0
            } else {
                font_size * 0.56
            };
            let rw = if right.is_empty() {
                0.0
            } else {
                font_size * 0.56
            };

            draw_delim_svg(out, left, x, top_y - 2.0, bot_y + 2.0, lw, fg);

            let mut cy = top_y;
            for (r_idx, row) in rows.iter().enumerate() {
                let row_base = cy + row_asc[r_idx];
                let mut cx = x + lw + font_size * 0.10;
                for (c_idx, cell) in row.iter().enumerate() {
                    let cm = measure_node(cell, cell_fs, false);
                    let cell_x = if left == "{" && right.is_empty() {
                        cx
                    } else {
                        cx + (col_w[c_idx] - cm.w) * 0.5
                    };
                    render_node_svg(out, cell, cell_x, row_base, cell_fs, false, fg);
                    cx += col_w[c_idx] + col_gap;
                }
                cy += row_asc[r_idx] + row_desc[r_idx] + row_gap;
            }
            draw_delim_svg(out, right, x + m.w - rw, top_y - 2.0, bot_y + 2.0, rw, fg);
        }
        MathNode::Accent { kind, inner } => {
            let im = measure_node(inner, font_size, display);
            render_node_svg(out, inner, x, baseline_y, font_size, display, fg);
            let y = baseline_y - im.ascent - font_size * 0.06;
            let mid = x + im.w * 0.5;
            match kind {
                AccentKind::Bar => {
                    out.push_str(&format!(
                        "<line x1=\"{x:.1}\" y1=\"{y:.1}\" x2=\"{:.1}\" y2=\"{y:.1}\" stroke=\"{fg}\" stroke-width=\"1.1\"/>",
                        x + im.w
                    ));
                }
                AccentKind::Hat => {
                    let r = (im.w * 0.42).clamp(3.0, 8.0);
                    out.push_str(&format!(
                        "<path d=\"M {:.1} {:.1} L {mid:.1} {:.1} L {:.1} {:.1}\" fill=\"none\" stroke=\"{fg}\" stroke-width=\"1.1\"/>",
                        mid - r,
                        y + 2.0,
                        y - 2.5,
                        mid + r,
                        y + 2.0
                    ));
                }
                AccentKind::Vec => {
                    let x2 = x + im.w;
                    out.push_str(&format!(
                        "<path d=\"M {x:.1} {y:.1} L {x2:.1} {y:.1} M {:.1} {:.1} L {x2:.1} {y:.1} L {:.1} {:.1}\" fill=\"none\" stroke=\"{fg}\" stroke-width=\"1.1\"/>",
                        x2 - 3.5,
                        y - 2.5,
                        x2 - 3.5,
                        y + 2.5
                    ));
                }
                AccentKind::Dot => {
                    out.push_str(&format!(
                        "<circle cx=\"{mid:.1}\" cy=\"{:.1}\" r=\"1.3\" fill=\"{fg}\"/>",
                        y - 1.0
                    ));
                }
                AccentKind::Tilde => {
                    let r = (im.w * 0.45).clamp(3.5, 8.0);
                    out.push_str(&format!(
                        "<path d=\"M {:.1} {y:.1} Q {:.1} {:.1} {mid:.1} {y:.1} T {:.1} {y:.1}\" fill=\"none\" stroke=\"{fg}\" stroke-width=\"1.1\"/>",
                        mid - r,
                        mid - r * 0.5,
                        y - 3.0,
                        mid + r
                    ));
                }
            }
        }
    }
}

/// Renders a LaTeX math expression into a clean, self-contained SVG 1.1 string.
pub fn render_latex_to_svg(expr: &str, display: bool, fg_hex: &str, font_size_px: f32) -> String {
    let fg = if fg_hex.trim().is_empty() {
        "#222222"
    } else {
        fg_hex.trim()
    };
    let fs = font_size_px.clamp(11.0, 28.0) * if display { 1.12 } else { 1.0 };
    let mut parser = TexParser::new(expr.trim());
    let ast = parser.parse_seq_until(false, false, false);
    let m = measure_node(&ast, fs, display);
    let pad_x = if display { 10.0 } else { 3.0 };
    let pad_y = if display { 8.0 } else { 3.0 };
    let w = (m.w + pad_x * 2.0).max(16.0);
    let h = (m.h() + pad_y * 2.0).max(fs * 1.2);
    let baseline = pad_y + m.ascent;

    let mut svg = format!(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"{w:.1}\" height=\"{h:.1}\" viewBox=\"0 0 {w:.1} {h:.1}\">"
    );
    render_node_svg(&mut svg, &ast, pad_x, baseline, fs, display, fg);
    svg.push_str("</svg>");
    svg
}

// ============================================================================
// Part 2: Pure-Rust Mermaid Flowchart & Sequence Diagram -> SVG 1.1 Renderer
// ============================================================================

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum NodeShape {
    Rect,
    Rounded,
    Stadium,
    Diamond,
    Circle,
}

#[derive(Debug, Clone)]
struct FlowNode {
    label: String,
    shape: NodeShape,
}

#[derive(Debug, Clone)]
struct FlowEdge {
    from: String,
    to: String,
    label: String,
    dashed: bool,
    thick: bool,
}

fn parse_node_token(raw: &str) -> (String, Option<(String, NodeShape)>) {
    let s = raw.trim();
    if let Some(i) = s.find("([") {
        if let Some(end) = s.rfind("])") {
            let id = s[..i].trim().to_string();
            let lbl = s[i + 2..end].trim().trim_matches('"').to_string();
            return (id, Some((lbl, NodeShape::Stadium)));
        }
    }
    if let Some(i) = s.find("((") {
        if let Some(end) = s.rfind("))") {
            let id = s[..i].trim().to_string();
            let lbl = s[i + 2..end].trim().trim_matches('"').to_string();
            return (id, Some((lbl, NodeShape::Circle)));
        }
    }
    if let Some(i) = s.find('[') {
        if let Some(end) = s.rfind(']') {
            let id = s[..i].trim().to_string();
            let lbl = s[i + 1..end].trim().trim_matches('"').to_string();
            return (id, Some((lbl, NodeShape::Rect)));
        }
    }
    if let Some(i) = s.find('(') {
        if let Some(end) = s.rfind(')') {
            let id = s[..i].trim().to_string();
            let lbl = s[i + 1..end].trim().trim_matches('"').to_string();
            return (id, Some((lbl, NodeShape::Rounded)));
        }
    }
    if let Some(i) = s.find('{') {
        if let Some(end) = s.rfind('}') {
            let id = s[..i].trim().to_string();
            let lbl = s[i + 1..end].trim().trim_matches('"').to_string();
            return (id, Some((lbl, NodeShape::Diamond)));
        }
    }
    (s.to_string(), None)
}

fn find_edge_op(line: &str) -> Option<(usize, usize, bool, bool)> {
    // Returns (start, end, dashed, thick)
    let ops: [(&str, bool, bool); 6] = [
        ("-.->", true, false),
        ("==>", false, true),
        ("-->", false, false),
        ("---", false, false),
        ("->", false, false),
        ("-.-", true, false),
    ];
    let mut best: Option<(usize, usize, bool, bool)> = None;
    for (op, dashed, thick) in ops {
        if let Some(pos) = line.find(op) {
            let end = pos + op.len();
            if best.is_none_or(|b| pos < b.0 || (pos == b.0 && end > b.1)) {
                best = Some((pos, end, dashed, thick));
            }
        }
    }
    best
}

fn render_flowchart_svg(lines: &[&str], horizontal: bool, dark: bool) -> Option<String> {
    let mut nodes: Vec<FlowNode> = Vec::new();
    let mut node_idx: HashMap<String, usize> = HashMap::new();
    let mut edges: Vec<FlowEdge> = Vec::new();

    let mut ensure_node = |raw: &str| -> Option<String> {
        let (id, info) = parse_node_token(raw);
        if id.is_empty() {
            return None;
        }
        if let Some(&idx) = node_idx.get(&id) {
            if let Some((lbl, shape)) = info {
                nodes[idx].label = lbl;
                nodes[idx].shape = shape;
            }
        } else {
            let (label, shape) = info.unwrap_or_else(|| (id.clone(), NodeShape::Rect));
            let idx = nodes.len();
            nodes.push(FlowNode { label, shape });
            node_idx.insert(id.clone(), idx);
        }
        Some(id)
    };

    for &raw_line in lines {
        let trimmed = raw_line.trim().trim_end_matches(';');
        if trimmed.is_empty()
            || trimmed.starts_with("%%")
            || trimmed.starts_with("subgraph ")
            || trimmed == "end"
            || trimmed.starts_with("style ")
            || trimmed.starts_with("classDef ")
            || trimmed.starts_with("class ")
        {
            continue;
        }
        // Support chained edges `A --> B --> C`
        let mut rest = trimmed;
        let mut prev_id: Option<String> = None;
        let mut matched_edge = false;
        while let Some((s, e, dashed, thick)) = find_edge_op(rest) {
            matched_edge = true;
            let lhs = rest[..s].trim();
            let from_id = if !lhs.is_empty() {
                ensure_node(lhs)
            } else {
                prev_id.clone()
            };
            let mut after = rest[e..].trim();
            let mut edge_lbl = String::new();
            if let Some(stripped) = after.strip_prefix('|') {
                if let Some(close) = stripped.find('|') {
                    edge_lbl = stripped[..close].trim().to_string();
                    after = stripped[close + 1..].trim();
                }
            }
            let next_op = find_edge_op(after);
            let rhs_str = match next_op {
                Some((ns, _, _, _)) => after[..ns].trim(),
                None => after,
            };
            let to_id = ensure_node(rhs_str);
            if let (Some(f), Some(t)) = (from_id, to_id.clone()) {
                edges.push(FlowEdge {
                    from: f,
                    to: t,
                    label: edge_lbl,
                    dashed,
                    thick,
                });
            }
            prev_id = to_id;
            if let Some((ns, _, _, _)) = next_op {
                rest = &after[ns..];
            } else {
                break;
            }
        }
        if !matched_edge {
            let _ = ensure_node(trimmed);
        }
    }

    if nodes.is_empty() {
        return None;
    }

    // Layered layout (BFS topological depth)
    let n = nodes.len();
    let mut adj: Vec<Vec<usize>> = vec![Vec::new(); n];
    let mut indeg = vec![0usize; n];
    for e in &edges {
        if let (Some(&u), Some(&v)) = (node_idx.get(&e.from), node_idx.get(&e.to)) {
            if u != v {
                adj[u].push(v);
                indeg[v] += 1;
            }
        }
    }

    let mut layer = vec![0usize; n];
    let mut q: VecDeque<usize> = VecDeque::new();
    for (i, &d) in indeg.iter().enumerate() {
        if d == 0 {
            q.push_back(i);
        }
    }
    let mut visited = HashSet::new();
    while let Some(u) = q.pop_front() {
        visited.insert(u);
        for &v in &adj[u] {
            if layer[v] < layer[u] + 1 && layer[u] < n {
                layer[v] = layer[u] + 1;
            }
            if !visited.contains(&v) {
                indeg[v] = indeg[v].saturating_sub(1);
                if indeg[v] == 0 {
                    q.push_back(v);
                }
            }
        }
    }
    let max_layer = layer.iter().copied().max().unwrap_or(0);
    let mut buckets: Vec<Vec<usize>> = vec![Vec::new(); max_layer + 1];
    for (i, &l) in layer.iter().enumerate() {
        buckets[l].push(i);
    }

    let font_size = 13.0f32;
    let node_dims: Vec<(f32, f32)> = nodes
        .iter()
        .map(|nd| {
            let tw = text_width_px(&nd.label, font_size).max(40.0);
            match nd.shape {
                NodeShape::Diamond => ((tw + 44.0).max(88.0), 50.0),
                NodeShape::Circle => {
                    let d = (tw + 26.0).max(48.0);
                    (d, d)
                }
                _ => ((tw + 28.0).max(76.0), 38.0),
            }
        })
        .collect();

    let pad = 22.0f32;
    let gap_primary = 56.0f32;
    let gap_cross = 28.0f32;
    let mut pos: Vec<(f32, f32)> = vec![(0.0, 0.0); n]; // center (cx, cy)

    let total_w: f32;
    let total_h: f32;

    if !horizontal {
        let layer_widths: Vec<f32> = buckets
            .iter()
            .map(|b| {
                b.iter().map(|&i| node_dims[i].0).sum::<f32>()
                    + gap_cross * b.len().saturating_sub(1) as f32
            })
            .collect();
        let max_row_w = layer_widths.iter().copied().fold(0.0f32, f32::max);
        let mut cy = pad;
        for (l, b) in buckets.iter().enumerate() {
            let row_h = b.iter().map(|&i| node_dims[i].1).fold(38.0f32, f32::max);
            let mut cx = pad + (max_row_w - layer_widths[l]) * 0.5;
            for &i in b {
                let (w, _h) = node_dims[i];
                pos[i] = (cx + w * 0.5, cy + row_h * 0.5);
                cx += w + gap_cross;
            }
            cy += row_h
                + if l + 1 < buckets.len() {
                    gap_primary
                } else {
                    0.0
                };
        }
        total_w = max_row_w + pad * 2.0;
        total_h = cy + pad;
    } else {
        let layer_heights: Vec<f32> = buckets
            .iter()
            .map(|b| {
                b.iter().map(|&i| node_dims[i].1).sum::<f32>()
                    + gap_cross * b.len().saturating_sub(1) as f32
            })
            .collect();
        let max_col_h = layer_heights.iter().copied().fold(0.0f32, f32::max);
        let mut cx = pad;
        for (l, b) in buckets.iter().enumerate() {
            let col_w = b.iter().map(|&i| node_dims[i].0).fold(76.0f32, f32::max);
            let mut cy = pad + (max_col_h - layer_heights[l]) * 0.5;
            for &i in b {
                let (_w, h) = node_dims[i];
                pos[i] = (cx + col_w * 0.5, cy + h * 0.5);
                cy += h + gap_cross;
            }
            cx += col_w
                + if l + 1 < buckets.len() {
                    gap_primary
                } else {
                    0.0
                };
        }
        total_w = cx + pad;
        total_h = max_col_h + pad * 2.0;
    }

    let bg = if dark { "#1e222a" } else { "#ffffff" };
    let node_fill = if dark { "#263244" } else { "#eff6ff" };
    let node_stroke = if dark { "#60a5fa" } else { "#2563eb" };
    let fg = if dark { "#e5e7eb" } else { "#1f2937" };
    let edge_col = if dark { "#9ca3af" } else { "#4b5563" };
    let lbl_bg = if dark { "#1e222a" } else { "#ffffff" };

    let mut svg = format!(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"{total_w:.1}\" height=\"{total_h:.1}\" viewBox=\"0 0 {total_w:.1} {total_h:.1}\">\
         <rect width=\"100%\" height=\"100%\" rx=\"6\" fill=\"{bg}\"/>"
    );

    // Draw edges first
    for e in &edges {
        let (Some(&u), Some(&v)) = (node_idx.get(&e.from), node_idx.get(&e.to)) else {
            continue;
        };
        let (x1, y1) = pos[u];
        let (x2, y2) = pos[v];
        let (w1, h1) = node_dims[u];
        let (w2, h2) = node_dims[v];
        let (sx, sy, ex, ey) = if !horizontal {
            if y2 >= y1 {
                (x1, y1 + h1 * 0.5, x2, y2 - h2 * 0.5 - 2.0)
            } else {
                (x1, y1 - h1 * 0.5, x2, y2 + h2 * 0.5 + 2.0)
            }
        } else if x2 >= x1 {
            (x1 + w1 * 0.5, y1, x2 - w2 * 0.5 - 2.0, y2)
        } else {
            (x1 - w1 * 0.5, y1, x2 + w2 * 0.5 + 2.0, y2)
        };
        let dash = if e.dashed {
            " stroke-dasharray=\"5,4\""
        } else {
            ""
        };
        let sw = if e.thick { "2.4" } else { "1.5" };
        let mx = (sx + ex) * 0.5;
        let my = (sy + ey) * 0.5;
        if !horizontal {
            svg.push_str(&format!(
                "<path d=\"M {sx:.1} {sy:.1} C {sx:.1} {my:.1} {ex:.1} {my:.1} {ex:.1} {ey:.1}\" fill=\"none\" stroke=\"{edge_col}\" stroke-width=\"{sw}\"{dash}/>"
            ));
        } else {
            svg.push_str(&format!(
                "<path d=\"M {sx:.1} {sy:.1} C {mx:.1} {sy:.1} {mx:.1} {ey:.1} {ex:.1} {ey:.1}\" fill=\"none\" stroke=\"{edge_col}\" stroke-width=\"{sw}\"{dash}/>"
            ));
        }
        // Arrowhead
        let dx = ex - sx;
        let dy = ey - sy;
        let len = (dx * dx + dy * dy).sqrt().max(1.0);
        let ux = if !horizontal { 0.0 } else { dx / len };
        let uy = if !horizontal {
            if dy >= 0.0 {
                1.0
            } else {
                -1.0
            }
        } else {
            0.0
        };
        let px = -uy;
        let py = ux;
        let ax1 = ex - ux * 8.0 + px * 4.2;
        let ay1 = ey - uy * 8.0 + py * 4.2;
        let ax2 = ex - ux * 8.0 - px * 4.2;
        let ay2 = ey - uy * 8.0 - py * 4.2;
        svg.push_str(&format!(
            "<polygon points=\"{ex:.1},{ey:.1} {ax1:.1},{ay1:.1} {ax2:.1},{ay2:.1}\" fill=\"{edge_col}\"/>"
        ));
        if !e.label.is_empty() {
            let lw = text_width_px(&e.label, 11.0) + 10.0;
            svg.push_str(&format!(
                "<rect x=\"{:.1}\" y=\"{:.1}\" width=\"{lw:.1}\" height=\"18\" rx=\"3\" fill=\"{lbl_bg}\" stroke=\"{edge_col}\" stroke-width=\"0.5\"/>\
                 <text x=\"{mx:.1}\" y=\"{:.1}\" text-anchor=\"middle\" fill=\"{fg}\" font-size=\"11\" font-family=\"Microsoft YaHei, Segoe UI, sans-serif\">{}</text>",
                mx - lw * 0.5,
                my - 9.0,
                my + 4.0,
                esc_xml(&e.label)
            ));
        }
    }

    // Draw nodes
    for (i, nd) in nodes.iter().enumerate() {
        let (cx, cy) = pos[i];
        let (w, h) = node_dims[i];
        let x = cx - w * 0.5;
        let y = cy - h * 0.5;
        match nd.shape {
            NodeShape::Rect => svg.push_str(&format!(
                "<rect x=\"{x:.1}\" y=\"{y:.1}\" width=\"{w:.1}\" height=\"{h:.1}\" rx=\"4\" fill=\"{node_fill}\" stroke=\"{node_stroke}\" stroke-width=\"1.5\"/>"
            )),
            NodeShape::Rounded => svg.push_str(&format!(
                "<rect x=\"{x:.1}\" y=\"{y:.1}\" width=\"{w:.1}\" height=\"{h:.1}\" rx=\"12\" fill=\"{node_fill}\" stroke=\"{node_stroke}\" stroke-width=\"1.5\"/>"
            )),
            NodeShape::Stadium => svg.push_str(&format!(
                "<rect x=\"{x:.1}\" y=\"{y:.1}\" width=\"{w:.1}\" height=\"{h:.1}\" rx=\"{:.1}\" fill=\"{node_fill}\" stroke=\"{node_stroke}\" stroke-width=\"1.5\"/>",
                h * 0.5
            )),
            NodeShape::Circle => svg.push_str(&format!(
                "<circle cx=\"{cx:.1}\" cy=\"{cy:.1}\" r=\"{:.1}\" fill=\"{node_fill}\" stroke=\"{node_stroke}\" stroke-width=\"1.5\"/>",
                w * 0.5
            )),
            NodeShape::Diamond => svg.push_str(&format!(
                "<polygon points=\"{cx:.1},{y:.1} {:.1},{cy:.1} {cx:.1},{:.1} {x:.1},{cy:.1}\" fill=\"{node_fill}\" stroke=\"{node_stroke}\" stroke-width=\"1.5\"/>",
                x + w,
                y + h
            )),
        }
        svg.push_str(&format!(
            "<text x=\"{cx:.1}\" y=\"{:.1}\" text-anchor=\"middle\" fill=\"{fg}\" font-size=\"{font_size:.1}\" font-family=\"Microsoft YaHei, Segoe UI, sans-serif\">{}</text>",
            cy + 4.5,
            esc_xml(&nd.label)
        ));
    }

    svg.push_str("</svg>");
    Some(svg)
}

fn render_sequence_svg(lines: &[&str], dark: bool) -> Option<String> {
    let mut participants: Vec<(String, String)> = Vec::new(); // (id, label)
    let mut p_idx: HashMap<String, usize> = HashMap::new();
    let mut messages: Vec<(usize, usize, String, bool)> = Vec::new();

    let mut ensure_p = |id: &str, label: Option<&str>| -> usize {
        if let Some(&idx) = p_idx.get(id) {
            if let Some(lbl) = label {
                participants[idx].1 = lbl.to_string();
            }
            idx
        } else {
            let idx = participants.len();
            participants.push((id.to_string(), label.unwrap_or(id).to_string()));
            p_idx.insert(id.to_string(), idx);
            idx
        }
    };

    for &raw in lines {
        let t = raw.trim();
        if t.is_empty() || t.starts_with("%%") {
            continue;
        }
        if let Some(rest) = t
            .strip_prefix("participant ")
            .or_else(|| t.strip_prefix("actor "))
        {
            if let Some((id, lbl)) = rest.split_once(" as ") {
                ensure_p(id.trim(), Some(lbl.trim()));
            } else {
                ensure_p(rest.trim(), None);
            }
            continue;
        }
        for (op, dashed) in [("-->>", true), ("->>", false), ("-->", true), ("->", false)] {
            if let Some((lhs, rhs_all)) = t.split_once(op) {
                let (rhs, msg) = rhs_all
                    .split_once(':')
                    .map(|(a, b)| (a.trim(), b.trim()))
                    .unwrap_or((rhs_all.trim(), ""));
                if !lhs.trim().is_empty() && !rhs.is_empty() {
                    let u = ensure_p(lhs.trim(), None);
                    let v = ensure_p(rhs, None);
                    messages.push((u, v, msg.to_string(), dashed));
                }
                break;
            }
        }
    }

    if participants.is_empty() {
        return None;
    }

    let col_step = 155.0f32;
    let pad_x = 30.0f32;
    let top_box_h = 34.0f32;
    let row_step = 42.0f32;
    let total_w = pad_x * 2.0 + (participants.len().saturating_sub(1) as f32) * col_step + 110.0;
    let lifeline_top = 20.0 + top_box_h;
    let lifeline_bot = lifeline_top + 26.0 + (messages.len().max(1) as f32) * row_step;
    let total_h = lifeline_bot + 24.0;

    let bg = if dark { "#1e222a" } else { "#ffffff" };
    let box_fill = if dark { "#263244" } else { "#eff6ff" };
    let box_stroke = if dark { "#60a5fa" } else { "#2563eb" };
    let fg = if dark { "#e5e7eb" } else { "#1f2937" };
    let line_col = if dark { "#6b7280" } else { "#9ca3af" };

    let mut svg = format!(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"{total_w:.1}\" height=\"{total_h:.1}\" viewBox=\"0 0 {total_w:.1} {total_h:.1}\">\
         <rect width=\"100%\" height=\"100%\" rx=\"6\" fill=\"{bg}\"/>"
    );

    let xs: Vec<f32> = (0..participants.len())
        .map(|i| pad_x + 55.0 + (i as f32) * col_step)
        .collect();

    for (i, (_, lbl)) in participants.iter().enumerate() {
        let cx = xs[i];
        let bw = (text_width_px(lbl, 12.5) + 24.0).clamp(84.0, 140.0);
        svg.push_str(&format!(
            "<line x1=\"{cx:.1}\" y1=\"{lifeline_top:.1}\" x2=\"{cx:.1}\" y2=\"{lifeline_bot:.1}\" stroke=\"{line_col}\" stroke-width=\"1.2\" stroke-dasharray=\"4,4\"/>\
             <rect x=\"{:.1}\" y=\"20\" width=\"{bw:.1}\" height=\"{top_box_h:.1}\" rx=\"5\" fill=\"{box_fill}\" stroke=\"{box_stroke}\" stroke-width=\"1.4\"/>\
             <text x=\"{cx:.1}\" y=\"41.5\" text-anchor=\"middle\" fill=\"{fg}\" font-size=\"12.5\" font-family=\"Microsoft YaHei, Segoe UI, sans-serif\">{}</text>",
            cx - bw * 0.5,
            esc_xml(lbl)
        ));
    }

    for (idx, (u, v, msg, dashed)) in messages.iter().enumerate() {
        let y = lifeline_top + 32.0 + (idx as f32) * row_step;
        let x1 = xs[*u];
        let x2 = xs[*v];
        let dash = if *dashed {
            " stroke-dasharray=\"5,4\""
        } else {
            ""
        };
        if u == v {
            svg.push_str(&format!(
                "<path d=\"M {x1:.1} {y:.1} L {:.1} {y:.1} L {:.1} {:.1} L {x1:.1} {:.1}\" fill=\"none\" stroke=\"{fg}\" stroke-width=\"1.4\"{dash}/>",
                x1 + 36.0,
                x1 + 36.0,
                y + 18.0,
                y + 18.0
            ));
            svg.push_str(&format!(
                "<text x=\"{:.1}\" y=\"{:.1}\" fill=\"{fg}\" font-size=\"11.5\" font-family=\"Microsoft YaHei, Segoe UI, sans-serif\">{}</text>",
                x1 + 42.0,
                y + 12.0,
                esc_xml(msg)
            ));
        } else {
            let dir = if x2 > x1 { 1.0 } else { -1.0 };
            svg.push_str(&format!(
                "<line x1=\"{x1:.1}\" y1=\"{y:.1}\" x2=\"{x2:.1}\" y2=\"{y:.1}\" stroke=\"{fg}\" stroke-width=\"1.4\"{dash}/>\
                 <polygon points=\"{x2:.1},{y:.1} {:.1},{:.1} {:.1},{:.1}\" fill=\"{fg}\"/>\
                 <text x=\"{:.1}\" y=\"{:.1}\" text-anchor=\"middle\" fill=\"{fg}\" font-size=\"11.5\" font-family=\"Microsoft YaHei, Segoe UI, sans-serif\">{}</text>",
                x2 - dir * 8.0,
                y - 4.0,
                x2 - dir * 8.0,
                y + 4.0,
                (x1 + x2) * 0.5,
                y - 6.0,
                esc_xml(msg)
            ));
        }
    }

    svg.push_str("</svg>");
    Some(svg)
}

/// Renders supported Mermaid diagrams (`flowchart`, `graph`, `sequenceDiagram`) into native SVG 1.1.
/// Returns `None` for unsupported diagram types so the caller can gracefully keep the code card.
pub fn render_mermaid_to_svg(source: &str, dark_mode: bool) -> Option<String> {
    let mut lines = source
        .lines()
        .map(str::trim)
        .filter(|l| !l.is_empty() && !l.starts_with("%%"));
    let first = lines.next()?;
    let lower = first.to_ascii_lowercase();
    let rest: Vec<&str> = lines.collect();
    if lower.starts_with("flowchart") || lower.starts_with("graph") {
        let horizontal = lower.contains(" lr") || lower.contains(" rl");
        render_flowchart_svg(&rest, horizontal, dark_mode)
    } else if lower.starts_with("sequencediagram") {
        render_sequence_svg(&rest, dark_mode)
    } else {
        None
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn renders_complex_latex_to_valid_svg() {
        let svg = render_latex_to_svg(
            r"\frac{-b \pm \sqrt{b^2 - 4ac}}{2a} = \sum_{i=1}^{n} \alpha_i",
            true,
            "#111111",
            16.0,
        );
        assert!(svg.starts_with("<svg "));
        assert!(svg.contains("<line "));
        assert!(svg.contains("<path "));
        assert!(svg.contains("∑"));
        assert!(svg.contains("α"));
        assert!(svg.ends_with("</svg>"));
    }

    #[test]
    fn renders_mermaid_flowchart_and_sequence_to_svg() {
        let flow = render_mermaid_to_svg(
            "flowchart LR\nA[开始] --> B{判断}\nB -->|是| C([完成])\n",
            false,
        )
        .unwrap();
        assert!(flow.contains("<polygon "));
        assert!(flow.contains("开始"));
        assert!(flow.contains("完成"));

        let seq = render_mermaid_to_svg(
            "sequenceDiagram\nClient->>Server: Sync\nServer-->>Client: Delta\n",
            true,
        )
        .unwrap();
        assert!(seq.contains("Client"));
        assert!(seq.contains("Delta"));
    }
}
