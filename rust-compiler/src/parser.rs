use crate::ast::{
    BinaryOp, Expr, FunctionDecl, Literal, Module, Stmt, UnaryOp,
};
use crate::lexer::{Token, TokenKind};

pub struct Parser {
    tokens: Vec<Token>,
    pos: usize,
}


impl Parser {
    pub fn new(tokens: Vec<Token>) -> Self {
        Parser { tokens, pos: 0 }
    }

    pub fn parse_module(mut self) -> Result<Module, String> {
        let mut module = Module::new();
        while !self.check(TokenKind::End) {
            let stmt = self.parse_statement()?;
            match stmt {
                Stmt::Function { name, parameters, return_annotation, body } => {
                    module.functions.push(FunctionDecl { name, parameters, return_annotation, body });
                }
                _ => module.statements.push(stmt),
            }
        }
        Ok(module)
    }

    fn parse_statement(&mut self) -> Result<Stmt, String> {
        let kind = self.peek().kind.clone();
        match kind {
            TokenKind::Let | TokenKind::Const => self.parse_let(),
            TokenKind::Import => self.parse_import(),
            TokenKind::Return => self.parse_return(),
            TokenKind::If => self.parse_if(),
            TokenKind::While => self.parse_while(),
            TokenKind::Do => self.parse_do_while(),
            TokenKind::For => self.parse_for(),
            TokenKind::Struct => self.parse_struct(),
            TokenKind::Enum => self.parse_enum(),
            TokenKind::Try => self.parse_try(),
            TokenKind::Fn => self.parse_function(),
            TokenKind::LBrace => Ok(Stmt::Block { statements: self.parse_block_body()? }),
            TokenKind::Break => {
                self.advance();
                self.consume_semi()?;
                Ok(Stmt::Break)
            }
            TokenKind::Continue => {
                self.advance();
                self.consume_semi()?;
                Ok(Stmt::Continue)
            }
            _ => {
                // Could be an assignment or expression statement
                if self.peek().kind == TokenKind::Identifier
                    && self.peek_next().kind == TokenKind::Equal
                {
                    self.parse_assign()
                } else {
                    let expr = self.parse_expression()?;
                    self.consume_semi()?;
                    Ok(Stmt::Expr { expression: expr })
                }
            }
        }
    }

    fn parse_let(&mut self) -> Result<Stmt, String> {
        let is_const = self.peek().kind == TokenKind::Const;
        self.advance(); // let/const
        let name = self.expect_identifier()?;
        let annotation = if self.check(TokenKind::Colon) {
            self.advance();
            Some(self.expect_identifier()?)
        } else {
            None
        };
        self.expect(TokenKind::Equal, "expected '=' after variable declaration")?;
        let initializer = Some(self.parse_expression()?);
        self.consume_semi()?;
        Ok(Stmt::Let { name, annotation, initializer, is_const })
    }

    fn parse_import(&mut self) -> Result<Stmt, String> {
        self.advance(); // import
        let path_tok = self.expect_string()?;
        let path = lexer_decode_string(&path_tok.lexeme);
        self.consume_semi()?;
        Ok(Stmt::Import { path })
    }

    fn parse_return(&mut self) -> Result<Stmt, String> {
        self.advance(); // return
        let value = if self.check(TokenKind::Semi) {
            None
        } else {
            Some(self.parse_expression()?)
        };
        self.consume_semi()?;
        Ok(Stmt::Return { value })
    }

    fn parse_if(&mut self) -> Result<Stmt, String> {
        self.advance(); // if
        self.expect(TokenKind::LParen, "expected '(' after 'if'")?;
        let condition = self.parse_expression()?;
        self.expect(TokenKind::RParen, "expected ')' after if condition")?;
        let then_branch = self.parse_body()?;
        let else_branch = if self.check(TokenKind::Else) {
            self.advance();
            Some(self.parse_body()?)
        } else {
            None
        };
        Ok(Stmt::If { condition, then_branch, else_branch })
    }

    fn parse_while(&mut self) -> Result<Stmt, String> {
        self.advance(); // while
        self.expect(TokenKind::LParen, "expected '(' after 'while'")?;
        let condition = self.parse_expression()?;
        self.expect(TokenKind::RParen, "expected ')' after while condition")?;
        let body = self.parse_body()?;
        Ok(Stmt::While { condition, body })
    }

    fn parse_do_while(&mut self) -> Result<Stmt, String> {
        self.advance(); // do
        let body = self.parse_block_body()?;
        self.expect(TokenKind::While, "expected 'while' after do-while body")?;
        self.expect(TokenKind::LParen, "expected '(' after 'while'")?;
        let condition = self.parse_expression()?;
        self.expect(TokenKind::RParen, "expected ')' after do-while condition")?;
        self.consume_semi()?;
        Ok(Stmt::While { condition, body })
    }

    fn parse_for(&mut self) -> Result<Stmt, String> {
        self.advance(); // for
        self.expect(TokenKind::LParen, "expected '(' after 'for'")?;
        let init = if self.check(TokenKind::Semi) {
            None
        } else if self.check(TokenKind::Let) {
            Some(Box::new(self.parse_let()?))
        } else {
            Some(Box::new(Stmt::Expr { expression: self.parse_expression()? }))
        };
        // parse_let() already consumed its trailing ';'; only expect ';' for expression inits
        if !matches!(init.as_deref(), Some(Stmt::Let { .. })) {
            self.expect(TokenKind::Semi, "expected ';' after for init")?;
        }
        let condition = if self.check(TokenKind::Semi) {
            None
        } else {
            Some(self.parse_expression()?)
        };
        self.expect(TokenKind::Semi, "expected ';' after for condition")?;
        let update = if self.check(TokenKind::RParen) {
            None
        } else {
            Some(self.parse_expression()?)
        };
        self.expect(TokenKind::RParen, "expected ')' after for clauses")?;
        let body = self.parse_body()?;
        Ok(Stmt::For { init, condition, update, body })
    }

    fn parse_struct(&mut self) -> Result<Stmt, String> {
        self.advance(); // struct
        let name = self.expect_identifier()?;
        self.expect(TokenKind::LBrace, "expected '{' after struct name")?;
        let mut fields = Vec::new();
        while !self.check(TokenKind::RBrace) && !self.check(TokenKind::End) {
            let field_name = self.expect_identifier()?;
            self.expect(TokenKind::Colon, "expected ':' after field name")?;
            let field_type = self.expect_identifier()?;
            fields.push((field_name, field_type));
            if !self.check(TokenKind::Comma) { break; }
            self.advance();
        }
        self.expect(TokenKind::RBrace, "expected '}' after struct fields")?;
        self.consume_semi()?;
        Ok(Stmt::Struct { name, fields })
    }

    fn parse_enum(&mut self) -> Result<Stmt, String> {
        self.advance(); // enum
        let name = self.expect_identifier()?;
        self.expect(TokenKind::LBrace, "expected '{' after enum name")?;
        let mut variants = Vec::new();
        while !self.check(TokenKind::RBrace) && !self.check(TokenKind::End) {
            let variant = self.expect_identifier()?;
            variants.push(variant);
            if !self.check(TokenKind::Comma) { break; }
            self.advance();
        }
        self.expect(TokenKind::RBrace, "expected '}' after enum variants")?;
        self.consume_semi()?;
        Ok(Stmt::Enum { name, variants })
    }

    fn parse_try(&mut self) -> Result<Stmt, String> {
        self.advance(); // try
        let try_body = self.parse_block_body()?;
        self.expect(TokenKind::Catch, "expected 'catch' after try block")?;
        let catch_body = self.parse_block_body()?;
        Ok(Stmt::Try { try_body, catch_body })
    }

    fn parse_assign(&mut self) -> Result<Stmt, String> {
        let name = self.expect_identifier()?;
        self.advance(); // =
        let value = self.parse_expression()?;
        self.consume_semi()?;
        Ok(Stmt::Assign { name, value })
    }

    fn parse_function(&mut self) -> Result<Stmt, String> {
        self.advance(); // fn
        let name = self.expect_identifier()?;
        self.expect(TokenKind::LParen, "expected '(' after function name")?;
        let mut parameters = Vec::new();
        if !self.check(TokenKind::RParen) {
            loop {
                let param_name = self.expect_identifier()?;
                let param_annotation = if self.check(TokenKind::Colon) {
                    self.advance();
                    Some(self.expect_identifier()?)
                } else {
                    None
                };
                parameters.push((param_name, param_annotation));
                if !self.check(TokenKind::Comma) { break; }
                self.advance();
            }
        }
        self.expect(TokenKind::RParen, "expected ')' after parameters")?;
        let return_annotation = if self.check(TokenKind::Colon) {
            self.advance();
            Some(self.expect_identifier()?)
        } else {
            None
        };
        let body = self.parse_block_body()?;
        Ok(Stmt::Function { name, parameters, return_annotation, body })
    }

    fn parse_body(&mut self) -> Result<Vec<Stmt>, String> {
        if self.check(TokenKind::LBrace) {
            self.parse_block_body()
        } else {
            let stmt = self.parse_statement()?;
            Ok(vec![stmt])
        }
    }

    fn parse_block_body(&mut self) -> Result<Vec<Stmt>, String> {
        self.expect(TokenKind::LBrace, "expected '{'")?;
        let mut statements = Vec::new();
        while !self.check(TokenKind::RBrace) && !self.check(TokenKind::End) {
            statements.push(self.parse_statement()?);
        }
        self.expect(TokenKind::RBrace, "expected '}'")?;
        Ok(statements)
    }

    // --- Expressions ---

    fn parse_expression(&mut self) -> Result<Expr, String> {
        self.parse_ternary()
    }

    fn parse_ternary(&mut self) -> Result<Expr, String> {
        let condition = self.parse_or()?;
        if self.check(TokenKind::Question) {
            self.advance();
            let then_branch = self.parse_expression()?;
            self.expect(TokenKind::Colon, "expected ':' after ternary then-branch")?;
            let else_branch = self.parse_expression()?;
            return Ok(Expr::Ternary {
                condition: Box::new(condition),
                then_branch: Box::new(then_branch),
                else_branch: Box::new(else_branch),
            });
        }
        Ok(condition)
    }

    fn parse_or(&mut self) -> Result<Expr, String> {
        let mut left = self.parse_and()?;
        while self.check(TokenKind::OrOr) {
            let op_tok = self.advance();
            let right = self.parse_and()?;
            left = Expr::Binary {
                left: Box::new(left),
                op: BinaryOp::Or,
                right: Box::new(right),
            };
            let _ = op_tok;
        }
        Ok(left)
    }

    fn parse_and(&mut self) -> Result<Expr, String> {
        let mut left = self.parse_equality()?;
        while self.check(TokenKind::AndAnd) {
            self.advance();
            let right = self.parse_equality()?;
            left = Expr::Binary {
                left: Box::new(left),
                op: BinaryOp::And,
                right: Box::new(right),
            };
        }
        Ok(left)
    }

    fn parse_equality(&mut self) -> Result<Expr, String> {
        let mut left = self.parse_comparison()?;
        while self.check(TokenKind::EqualEqual) || self.check(TokenKind::BangEqual) {
            let op = if self.check(TokenKind::EqualEqual) { BinaryOp::Equal } else { BinaryOp::NotEqual };
            self.advance();
            let right = self.parse_comparison()?;
            left = Expr::Binary { left: Box::new(left), op, right: Box::new(right) };
        }
        Ok(left)
    }

    fn parse_comparison(&mut self) -> Result<Expr, String> {
        let mut left = self.parse_term()?;
        while self.check(TokenKind::Lt) || self.check(TokenKind::Gt)
            || self.check(TokenKind::LtEqual) || self.check(TokenKind::GtEqual)
        {
            let op = match self.peek().kind {
                TokenKind::Lt => BinaryOp::Less,
                TokenKind::Gt => BinaryOp::Greater,
                TokenKind::LtEqual => BinaryOp::LessEqual,
                TokenKind::GtEqual => BinaryOp::GreaterEqual,
                _ => unreachable!(),
            };
            self.advance();
            let right = self.parse_term()?;
            left = Expr::Binary { left: Box::new(left), op, right: Box::new(right) };
        }
        Ok(left)
    }

    fn parse_term(&mut self) -> Result<Expr, String> {
        let mut left = self.parse_factor()?;
        while self.check(TokenKind::Plus) || self.check(TokenKind::Minus) {
            let op = if self.check(TokenKind::Plus) { BinaryOp::Add } else { BinaryOp::Sub };
            self.advance();
            let right = self.parse_factor()?;
            left = Expr::Binary { left: Box::new(left), op, right: Box::new(right) };
        }
        Ok(left)
    }

    fn parse_factor(&mut self) -> Result<Expr, String> {
        let mut left = self.parse_unary()?;
        while self.check(TokenKind::Star) || self.check(TokenKind::Slash) || self.check(TokenKind::Percent) {
            let op = match self.peek().kind {
                TokenKind::Star => BinaryOp::Mul,
                TokenKind::Slash => BinaryOp::Div,
                TokenKind::Percent => BinaryOp::Mod,
                _ => unreachable!(),
            };
            self.advance();
            let right = self.parse_unary()?;
            left = Expr::Binary { left: Box::new(left), op, right: Box::new(right) };
        }
        Ok(left)
    }

    fn parse_unary(&mut self) -> Result<Expr, String> {
        if self.check(TokenKind::Bang) {
            self.advance();
            let operand = self.parse_unary()?;
            return Ok(Expr::Unary { op: UnaryOp::Not, operand: Box::new(operand) });
        }
        if self.check(TokenKind::Minus) {
            self.advance();
            let operand = self.parse_unary()?;
            return Ok(Expr::Unary { op: UnaryOp::Negate, operand: Box::new(operand) });
        }
        self.parse_call()
    }

    fn parse_call(&mut self) -> Result<Expr, String> {
        let mut expr = self.parse_primary()?;
        loop {
            if self.check(TokenKind::LParen) {
                self.advance();
                let args = self.parse_argument_list()?;
                self.expect(TokenKind::RParen, "expected ')' after call arguments")?;
                let callee = match &expr {
                    Expr::Identifier { name } => name.clone(),
                    _ => return Err(format!("{}:{}: cannot call non-identifier", self.peek().line, self.peek().column)),
                };
                expr = Expr::Call { callee, arguments: args };
            } else if self.check(TokenKind::Dot) {
                self.advance();
                let field = self.expect_identifier()?;
                expr = Expr::FieldAccess { object: Box::new(expr), field };
            } else if self.check(TokenKind::Lbracket) {
                self.advance();
                let index = self.parse_expression()?;
                self.expect(TokenKind::Rbracket, "expected ']' after index")?;
                expr = Expr::Index { object: Box::new(expr), index: Box::new(index) };
            } else {
                break;
            }
        }
        Ok(expr)
    }

    fn parse_argument_list(&mut self) -> Result<Vec<Expr>, String> {
        let mut args = Vec::new();
        if !self.check(TokenKind::RParen) {
            loop {
                args.push(self.parse_expression()?);
                if !self.check(TokenKind::Comma) { break; }
                self.advance();
            }
        }
        Ok(args)
    }

    fn parse_primary(&mut self) -> Result<Expr, String> {
        let tok = self.advance();
        match tok.kind {
            TokenKind::IntLiteral => {
                let v: i64 = tok.lexeme.parse().map_err(|_| format!("{}:{}: invalid integer literal", tok.line, tok.column))?;
                Ok(Expr::Literal { value: Literal::Int(v) })
            }
            TokenKind::FloatLiteral => {
                let v: f64 = tok.lexeme.parse().map_err(|_| format!("{}:{}: invalid float literal", tok.line, tok.column))?;
                Ok(Expr::Literal { value: Literal::Float(v) })
            }
            TokenKind::StringLiteral => {
                Ok(Expr::Literal { value: Literal::String(lexer_decode_string(&tok.lexeme)) })
            }
            TokenKind::True => Ok(Expr::Literal { value: Literal::Bool(true) }),
            TokenKind::False => Ok(Expr::Literal { value: Literal::Bool(false) }),
            TokenKind::Nil => Ok(Expr::Literal { value: Literal::Nil }),
            TokenKind::Identifier => Ok(Expr::Identifier { name: tok.lexeme }),
            TokenKind::LParen => {
                let expr = self.parse_expression()?;
                self.expect(TokenKind::RParen, "expected ')' after expression")?;
                Ok(expr)
            }
            TokenKind::Lbracket => {
                let mut elements = Vec::new();
                if !self.check(TokenKind::Rbracket) {
                    loop {
                        elements.push(self.parse_expression()?);
                        if !self.check(TokenKind::Comma) { break; }
                        self.advance();
                    }
                }
                self.expect(TokenKind::Rbracket, "expected ']' after array elements")?;
                Ok(Expr::Array { elements })
            }
            _ => Err(format!("{}:{}: unexpected token in expression", tok.line, tok.column)),
        }
    }

    // --- Helpers ---

    fn peek(&self) -> &Token {
        &self.tokens[self.pos]
    }

    fn peek_next(&self) -> &Token {
        &self.tokens[self.pos + 1]
    }

    fn advance(&mut self) -> Token {
        let tok = self.tokens[self.pos].clone();
        self.pos += 1;
        tok
    }

    fn check(&self, kind: TokenKind) -> bool {
        self.peek().kind == kind
    }

    fn expect(&mut self, kind: TokenKind, message: &str) -> Result<Token, String> {
        let tok = self.advance();
        if tok.kind != kind {
            return Err(format!("{}:{}: {}", tok.line, tok.column, message));
        }
        Ok(tok)
    }

    fn expect_identifier(&mut self) -> Result<String, String> {
        let tok = self.advance();
        if let TokenKind::Identifier = tok.kind {
            Ok(tok.lexeme)
        } else {
            Err(format!("{}:{}: expected an identifier", tok.line, tok.column))
        }
    }

    fn expect_string(&mut self) -> Result<Token, String> {
        let tok = self.advance();
        if let TokenKind::StringLiteral = tok.kind {
            Ok(tok)
        } else {
            Err(format!("{}:{}: expected a string literal", tok.line, tok.column))
        }
    }

    fn consume_semi(&mut self) -> Result<(), String> {
        self.expect(TokenKind::Semi, "expected ';'")?;
        Ok(())
    }
}

fn lexer_decode_string(lexeme: &str) -> String {
    // lexeme includes surrounding quotes
    let inner = &lexeme[1..lexeme.len() - 1];
    let mut out = String::new();
    let mut chars = inner.chars();
    while let Some(c) = chars.next() {
        if c == '\\' {
            match chars.next() {
                Some('n') => out.push('\n'),
                Some('t') => out.push('\t'),
                Some('r') => out.push('\r'),
                Some('"') => out.push('"'),
                Some('\\') => out.push('\\'),
                Some(c) => out.push(c),
                None => out.push('\\'),
            }
        } else {
            out.push(c);
        }
    }
    out
}
