// ============================================================================
// AndroidInputHook.s - hook de android::InputConsumer::consume (AArch64 / Android)
// ============================================================================
//
// POR QUE ISSO EXISTE EM ASSEMBLY
// -------------------------------
// O Dobby sobrescreve o inicio de InputConsumer::consume com um salto para
// este codigo. Quando o sistema chama consume(), na verdade cai aqui primeiro.
//
// No Android 17 o consume original escreve o resultado usando o registrador x8
// (retorno via ponteiro, o chamado "sret"). Uma funcao C++ comum como hook
// usaria o x8 para guardar o endereco da funcao que vai chamar, e o original
// escreveria o resultado em cima do trampolim (foi o SEGV_ACCERR que vimos).
// Em assembly nos controlamos exatamente quais registradores mexemos.
//
// RESUMO DO QUE O HOOK FAZ
//   1. Guarda o argumento `event` (AInputEvent**) e zera *event.
//   2. Chama o consume original (via trampolim do Dobby) com os argumentos
//      exatamente como o sistema passou.
//   3. Guarda o retorno do original.
//   4. Chama sonneAfterConsume(event) (em C++), que entrega o evento ao ImGui.
//   5. Devolve ao sistema o mesmo retorno que o original deu.
//
// CONVENCAO DE CHAMADA AArch64 (AAPCS64), so o que importa aqui
//   x0-x7   argumentos / retorno (x0, x1)
//   x8      ponteiro de retorno (sret); NAO pode ser alterado antes do original
//   x9-x17  temporarios: qualquer funcao pode destruir (x16/x17 sao "scratch")
//   x19-x28 callee-saved: quem usa precisa salvar e restaurar
//   x29     frame pointer, x30 = lr (endereco de retorno)
//   sp      stack pointer, SEMPRE alinhado em 16 bytes nas chamadas
//
// ARGUMENTOS DE consume(this, factory, consumeBatches, frameTime, seq, event)
//   x0 = this           x1 = factory        x2 = consumeBatches
//   x3 = frameTime      x4 = seq            x5 = event  (AInputEvent**)
//   Com sret os argumentos NAO mudam de registrador: so o x8 e extra.
// ============================================================================

        // Simbolos definidos/usados em Hooks.cpp. `.hidden` = so visiveis dentro
        // da libsonne.so. Isso e necessario para o `adrp` abaixo funcionar
        // (o linker nao aceita adrp contra simbolos exportaveis).
        .hidden gInputConsumerConsumeTrampoline
        .hidden sonneAfterConsume

        .text
        .align  2                       // instrucoes AArch64: alinhadas em 4 bytes
        .global _asmHookInputConsumerConsume   // exporta o nome para o C++ (DobbyHook)
        .hidden _asmHookInputConsumerConsume
        .type   _asmHookInputConsumerConsume, %function

_asmHookInputConsumerConsume:
        // --- Marcador de pouso para BTI (Branch Target Identification) --------
        // O Dobby chega aqui com um salto indireto (br). Em aparelhos com BTI
        // ativo, o destino precisa comecar com `bti c`. `hint #34` e a mesma
        // instrucao (e vira NOP onde BTI nao existe).
        hint    #34

        // --- Prologo: cria o frame e salva registradores -----------------------
        // Frame de 48 bytes (multiplo de 16, mantem o sp alinhado):
        //   [sp+0 ] x29, x30   frame pointer e endereco de retorno
        //   [sp+16] x19, x20   (x20 so completa o par; x19 e o que usamos)
        //   [sp+32] x21, x22   guardam o retorno do original
        stp     x29, x30, [sp, #-48]!   // sp -= 48 e grava x29/x30 em [sp]
        mov     x29, sp                 // novo frame pointer
        stp     x19, x20, [sp, #16]     // salva x19/x20 (callee-saved)
        stp     x21, x22, [sp, #32]     // salva x21/x22 (callee-saved)

        // --- Guarda `event` e zera *event --------------------------------------
        // x5 (event) e um registrador que o original pode destruir, entao
        // copiamos para x19, que sobrevive a chamadas.
        mov     x19, x5
        // Zerar *event antes da chamada garante que, depois dela, so tratamos
        // um evento que o original realmente preencheu. O cbz evita escrever
        // em um ponteiro nulo.
        cbz     x5, 1f                  // se event == nullptr, pula a escrita
        str     xzr, [x5]               // *event = nullptr (xzr = registrador zero)
1:

        // --- Carrega o endereco do consume original (trampolim do Dobby) ------
        // gInputConsumerConsumeTrampoline e uma variavel `void*` preenchida pelo
        // DobbyHook. adrp pega a pagina (4 KB) onde ela esta; :lo12: e o resto.
        // Usamos x16/x17 (scratch) para NAO tocar em x0-x8.
        adrp    x16, gInputConsumerConsumeTrampoline
2:
        ldr     x17, [x16, :lo12:gInputConsumerConsumeTrampoline]   // x17 = trampolim
        cbnz    x17, 3f                 // ja preenchido? segue para a chamada
        // Ainda nulo: o Dobby aplica o patch antes de gravar o trampolim, entao
        // uma chamada logo apos instalar o hook pode chegar aqui cedo demais.
        // Espera um instante e tenta de novo (x16 continua valendo).
        yield                           // dica de "espera" para a CPU
        b       2b
3:

        // --- Chama o consume original ------------------------------------------
        // x0-x5 (argumentos) e x8 (sret) estao exatamente como o sistema deixou:
        // nao mexemos neles desde a entrada. blr = chama x17 e grava o retorno
        // em x30 (por isso salvamos o x30 original no prologo).
        blr     x17

        // --- Guarda o retorno do original --------------------------------------
        // Se o retorno vem em registrador (ex.: status_t em w0), esta em x0 (e
        // possivelmente x1). Se vem via x8, ja foi escrito na memoria do
        // chamador e nao precisamos fazer nada. Salvamos x0/x1 porque a chamada
        // seguinte vai sobrescreve-los.
        mov     x21, x0
        mov     x22, x1

        // --- Entrega o evento ao ImGui -----------------------------------------
        // void sonneAfterConsume(AInputEvent **event)  (Hooks.cpp)
        mov     x0, x19                 // argumento 1 = event guardado no inicio
        bl      sonneAfterConsume       // bl = chamada normal (lr = proxima instrucao)

        // --- Restaura o retorno do original para o sistema ---------------------
        mov     x0, x21
        mov     x1, x22

        // --- Epilogo: devolve o estado como estava ------------------------------
        ldp     x21, x22, [sp, #32]     // restaura x21/x22
        ldp     x19, x20, [sp, #16]     // restaura x19/x20
        ldp     x29, x30, [sp], #48     // restaura x29/x30 e sp += 48
        ret                             // volta para quem chamou consume (usa x30)

        .size   _asmHookInputConsumerConsume, . - _asmHookInputConsumerConsume

// Evita que o linker marque a libsonne.so como exigindo pilha executavel.
        .section .note.GNU-stack, "", %progbits
