# inject(<source> <code> <code with the defect behind its switch>)
set(pad src/runtime_pad.c)
inject(${pad} [=[        s->hidden.buttons|=STICK_CLICKS;
        memset(s->clicks,0,sizeof(s->clicks));]=] [=[        if (input_defect==INPUT_HALF_CHORD) return 0;
        s->hidden.buttons|=STICK_CLICKS;
        memset(s->clicks,0,sizeof(s->clicks));]=])
inject(${pad} [=[if (now-s->clicks[i].since>=CHORD_WINDOW_US) given|=click;]=]
    [=[if (input_defect==INPUT_AT_ONCE || now-s->clicks[i].since>=CHORD_WINDOW_US) given|=click;]=])
inject(${pad} [=[    *hidden=hide ? held : *hidden & held;]=]
    [=[    if (input_defect==INPUT_NOT_HIDDEN) hide=false;
    *hidden=hide || (input_defect==INPUT_ALL_OR_NOTHING && *hidden) ? held : *hidden & held;]=])
inject(${pad} [=[hidden_keys[i]=held[i] && (hide || hidden_keys[i]);]=]
    [=[hidden_keys[i]=held[i] && ((hide && input_defect!=INPUT_NOT_HIDDEN) || hidden_keys[i]);]=])
inject(${pad} [=[const bool hide=s->captured || s->captures!=captures;]=]
    [=[const bool hide=s->captured || (s->captures!=captures && input_defect!=INPUT_ONLY_WHILE_READ);]=])
inject(${pad} [=[    if (!(analog & 1)) { d->left_x=]=] [=[    if (!(analog & 1) || input_defect==INPUT_ANALOG_LEAKS) { d->left_x=]=])
inject(gpu/shim/tsr_options_input.cpp [=[closing.Step(held.any() || escape_held, ImGui::GetTime())]=]
    [=[closing.Step(held.any() || escape_held, input_defect == INPUT_NO_TIMEOUT ? 0.0 : ImGui::GetTime())]=])
