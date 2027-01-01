# inject(<source> <code> <code with the defect behind its switch>)
set(save src/runtime_savedata.c)
inject(${save} [=[    FILE *f=fopen(temp,"wb");]=] [=[    if (param_defect==PARAM_IN_PLACE) snprintf(temp,sizeof(temp),"%s",path);
    FILE *f=fopen(temp,"wb");]=])
inject(${save} [=[    return failed ? ERR_INTERNAL : 0;
bad:]=] [=[    return failed && param_defect!=PARAM_FAILURE_IGNORED ? ERR_INTERNAL : 0;
bad:]=])
inject(${save} [=[    if (n!=1) { memset(p,0,sizeof(*p)); return -1; }]=]
    [=[    if (n!=1) { if (param_defect!=PARAM_PART_READ) memset(p,0,sizeof(*p)); return -1; }]=])
inject(${save} [=[    if (exists && !(mode & MODE_RDONLY)) remove_leftovers(meta);]=]
    [=[    if (exists && !(mode & MODE_RDONLY) && param_defect!=PARAM_LEFTOVERS_KEPT) remove_leftovers(meta);]=])
inject(${save} [=[if (tries==REPLACE_TRIES) break;]=] [=[if (tries==REPLACE_TRIES || param_defect==PARAM_ONE_TRY) break;]=])
