use std::str::Chars;

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum TokenKind {
    End,
    Identifier,
    IntLiteral,
    FloatLiteral,
    StringLiteral,
    Let,
    Const,
    Fn,
    Import,
    Return,
    If,
    Else,
    While,
    Do,
    Enum,
    Struct,
    For,
    Break,
    Continue,
    True,
    False,
    Nil,
    Try,
    Catch,
    LParen,
    RParen,
    LBrace,
    RBrace,
    Lbracket,
    Rbracket,
    Semi,
    Comma,
    Colon,
    Equal,
    EqualEqual,
    BangEqual,
    Lt,
    Gt,
    LtEqual,
    GtEqual,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Bang,
    AndAnd,
    OrOr,
    Dot,
    Question,
}

#[derive(Debug, Clone)]
pub struct Token {
    pub kind: TokenKind,
    pub lexeme: String,
    pub line: usize,
    pub column: usize,
}

const KEYWORDS: &[(&str, TokenKind)] = &[
    ("let", TokenKind::Let),
    ("const", TokenKind::Const),
    ("fn", TokenKind::Fn),
    ("import", TokenKind::Import),
    ("return", TokenKind::Return),
    ("if", TokenKind::If),
    ("else", TokenKind::Else),
    ("while", TokenKind::While),
    ("do", TokenKind::Do),
    ("enum", TokenKind::Enum),
    ("struct", TokenKind::Struct),
    ("for", TokenKind::For),
    ("break", TokenKind::Break),
    ("continue", TokenKind::Continue),
    ("true", TokenKind::True),
    ("false", TokenKind::False),
    ("nil", TokenKind::Nil),
    ("try", TokenKind::Try),
    ("catch", TokenKind::Catch),
];

pub struct Lexer<'a> {
    path: &'a str,
    chars: Chars<'a>,
    position: usize,
    line: usize,
    column: usize,
    current: Option<char>,
    next_char: Option<char>,
}

impl<'a> Lexer<'a> {
    pub fn new(source: &'a str, path: &'a str) -> Self {
        let mut chars = source.chars();
        let current = chars.next();
        let next_char = chars.next();
        Lexer {
            path,
            chars,
            position: 0,
            line: 1,
            column: 1,
            current,
            next_char,
        }
    }

    pub fn tokenize(mut self) -> Result<Vec<Token>, String> {
        let mut tokens = Vec::new();
        loop {
            let token = self.next_token()?;
            let line = token.line;
            let column = token.column;
            tokens.push(token);
            if matches!(tokens.last().unwrap().kind, TokenKind::End) {
                break;
            }
            let _ = (line, column);
        }
        Ok(tokens)
    }

    fn next_token(&mut self) -> Result<Token, String> {
        self.skip_whitespace_and_comments();
        let line = self.line;
        let column = self.column;

        let ch = match self.current {
            Some(c) => c,
            None => return Ok(Token { kind: TokenKind::End, lexeme: String::new(), line, column }),
        };

        match ch {
            '(' => { self.advance(); Ok(Token { kind: TokenKind::LParen, lexeme: "(".into(), line, column }) }
            ')' => { self.advance(); Ok(Token { kind: TokenKind::RParen, lexeme: ")".into(), line, column }) }
            '{' => { self.advance(); Ok(Token { kind: TokenKind::LBrace, lexeme: "{".into(), line, column }) }
            '}' => { self.advance(); Ok(Token { kind: TokenKind::RBrace, lexeme: "}".into(), line, column }) }
            '[' => { self.advance(); Ok(Token { kind: TokenKind::Lbracket, lexeme: "[".into(), line, column }) }
            ']' => { self.advance(); Ok(Token { kind: TokenKind::Rbracket, lexeme: "]".into(), line, column }) }
            ';' => { self.advance(); Ok(Token { kind: TokenKind::Semi, lexeme: ";".into(), line, column }) }
            ',' => { self.advance(); Ok(Token { kind: TokenKind::Comma, lexeme: ",".into(), line, column }) }
            ':' => { self.advance(); Ok(Token { kind: TokenKind::Colon, lexeme: ":".into(), line, column }) }
            '=' => {
                if self.next_char == Some('=') {
                    self.advance(); self.advance();
                    Ok(Token { kind: TokenKind::EqualEqual, lexeme: "==".into(), line, column })
                } else {
                    self.advance();
                    Ok(Token { kind: TokenKind::Equal, lexeme: "=".into(), line, column })
                }
            }
            '!' => {
                if self.next_char == Some('=') {
                    self.advance(); self.advance();
                    Ok(Token { kind: TokenKind::BangEqual, lexeme: "!=".into(), line, column })
                } else {
                    self.advance();
                    Ok(Token { kind: TokenKind::Bang, lexeme: "!".into(), line, column })
                }
            }
            '<' => {
                if self.next_char == Some('=') {
                    self.advance(); self.advance();
                    Ok(Token { kind: TokenKind::LtEqual, lexeme: "<=".into(), line, column })
                } else {
                    self.advance();
                    Ok(Token { kind: TokenKind::Lt, lexeme: "<".into(), line, column })
                }
            }
            '>' => {
                if self.next_char == Some('=') {
                    self.advance(); self.advance();
                    Ok(Token { kind: TokenKind::GtEqual, lexeme: ">=".into(), line, column })
                } else {
                    self.advance();
                    Ok(Token { kind: TokenKind::Gt, lexeme: ">".into(), line, column })
                }
            }
            '+' => { self.advance(); Ok(Token { kind: TokenKind::Plus, lexeme: "+".into(), line, column }) }
            '-' => { self.advance(); Ok(Token { kind: TokenKind::Minus, lexeme: "-".into(), line, column }) }
            '*' => { self.advance(); Ok(Token { kind: TokenKind::Star, lexeme: "*".into(), line, column }) }
            '/' => { self.advance(); Ok(Token { kind: TokenKind::Slash, lexeme: "/".into(), line, column }) }
            '%' => { self.advance(); Ok(Token { kind: TokenKind::Percent, lexeme: "%".into(), line, column }) }
            '.' => { self.advance(); Ok(Token { kind: TokenKind::Dot, lexeme: ".".into(), line, column }) }
            '?' => { self.advance(); Ok(Token { kind: TokenKind::Question, lexeme: "?".into(), line, column }) }
            '"' => self.scan_string(line, column),
            c if c.is_ascii_digit() => self.scan_number(line, column),
            c if c.is_ascii_alphabetic() || c == '_' => Ok(self.scan_identifier(line, column)),
            _ => {
                let c = ch;
                self.advance();
                Err(format!("{}:{}: unexpected character '{}'", self.path, line, c))
            }
        }
    }

    fn skip_whitespace_and_comments(&mut self) {
        loop {
            match self.current {
                Some(' ') | Some('\t') | Some('\r') => { self.advance(); }
                Some('\n') => { self.line += 1; self.column = 1; self.advance(); }
                Some('/') => {
                    if self.next_char == Some('/') {
                        self.advance(); self.advance();
                        while let Some(c) = self.current {
                            if c == '\n' { break; }
                            self.advance();
                        }
                    } else if self.next_char == Some('*') {
                        self.advance(); self.advance();
                        let mut closed = false;
                        while let Some(c) = self.current {
                            if c == '*' && self.next_char == Some('/') {
                                self.advance(); self.advance();
                                closed = true;
                                break;
                            }
                            if c == '\n' { self.line += 1; self.column = 1; }
                            else { self.column += 1; }
                            self.advance();
                        }
                        if !closed {
                            // unterminated block comment; treat as end
                            break;
                        }
                    } else {
                        break;
                    }
                }
                _ => break,
            }
        }
    }

    fn advance(&mut self) {
        if let Some(c) = self.current {
            if c == '\n' {
                self.line += 1;
                self.column = 1;
            } else {
                self.column += 1;
            }
            self.position += c.len_utf8();
        }
        self.current = self.next_char;
        self.next_char = self.chars.next();
    }

fn scan_string(&mut self, line: usize, column: usize) -> Result<Token, String> {
        // current is '"'
        self.advance(); // consume opening quote
        let mut s = String::new();
        loop {
            match self.current {
                Some('"') => {
                    self.advance();
                    return Ok(Token { kind: TokenKind::StringLiteral, lexeme: format!("\"{}\"", s), line, column });
                }
                Some('\\') => {
                    self.advance();
                    let esc = match self.current {
                        Some('n') => '\n',
                        Some('t') => '\t',
                        Some('r') => '\r',
                        Some('"') => '"',
                        Some('\\') => '\\',
                        Some(c) => {
                            self.advance();
                            return Err(format!("{}:{}: unknown escape '\\{}'", self.path, line, c));
                        }
                        None => return Err(format!("{}:{}: unterminated string", self.path, line)),
                    };
                    s.push(esc);
                    self.advance();
                }
                Some('\n') => return Err(format!("{}:{}: unterminated string", self.path, line)),
                Some(c) => {
                    s.push(c);
                    self.advance();
                }
                None => return Err(format!("{}:{}: unterminated string", self.path, line)),
            }
        }
    }

    fn scan_number(&mut self, line: usize, column: usize) -> Result<Token, String> {
        let mut s = String::new();
        while let Some(c) = self.current {
            if c.is_ascii_digit() {
                s.push(c);
                self.advance();
            } else if c == '.' {
                // peek next to ensure it's a float not a dot operator
                if self.next_char.map_or(false, |nc| nc.is_ascii_digit()) {
                    s.push(c);
                    self.advance();
                    while let Some(c2) = self.current {
                        if c2.is_ascii_digit() {
                            s.push(c2);
                            self.advance();
                        } else {
                            break;
                        }
                    }
                    return Ok(Token { kind: TokenKind::FloatLiteral, lexeme: s, line, column });
                } else {
                    break;
                }
            } else {
                break;
            }
        }
        Ok(Token { kind: TokenKind::IntLiteral, lexeme: s, line, column })
    }

    fn scan_identifier(&mut self, line: usize, column: usize) -> Token {
        let mut s = String::new();
        while let Some(c) = self.current {
            if c.is_ascii_alphanumeric() || c == '_' {
                s.push(c);
                self.advance();
            } else {
                break;
            }
        }
        let kind = KEYWORDS.iter()
            .find(|(kw, _)| *kw == s.as_str())
            .map(|(_, kind)| kind.clone())
            .unwrap_or(TokenKind::Identifier);
        Token { kind, lexeme: s, line, column }
    }
}
