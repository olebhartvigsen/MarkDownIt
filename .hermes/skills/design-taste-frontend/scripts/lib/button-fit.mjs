

import './help.mjs';

export const buttonNames=['solid','quiet','key','cuff','print','ticket','fold','oval','cut',
  'cushion','sound','underline','letter','bag','stack','door','date','splice','iris','curtain',
  'tray','book','compare','route','swatch'];

export function purpose(label) {
  if(!label)return;
  const s=label.normalize('NFC').trim().toLowerCase().replace(/\s+/gu,' ');
  if(/^download\b|(?:^| )(?:hent|download)$/u.test(s))return 'tray';
  if(/^(?:(?:pick|choose|try|mix|select) (?:your |the )?(?:colou?rs?|inks?)|farver? (?:vælg|bland|afprøv))$/u.test(s))return 'swatch';
  if(/^compare\b|(?:^| )sammenlign$/u.test(s))return 'compare';
  if(/^(?:(?:get |see |show )?directions|plan (?:a |your |the )?(?:route|journey)|how to get (?:here|there)|(?:rute|rejse|vej) planlæg|rutevejledning|vejvisning)(?:\b|$)/u.test(s))return 'route';
  if(/^read (?:(?:our|my|a|an|the|this|full|first|next|latest) )*(?:stor(?:y|ies)|books?|essays?|articles?|chapters?|journals?|guides?|magazines?|interviews?|recipes?)\b|(?:^| )(?:artikel|magasin|historie|bog|interview|kapitel|opskrift|essay|dagbog) læs(?:e)?$|^læseprøve\b/u.test(s))return 'book';
  if(/\b(?:buy|get|find|book|reserve|see|choose|order|your|view)\b.*\btickets?\b|^(?:billet(?:ter)?|adgang)\b|(?:billet(?:ter)?|pladser|billetter) (?:køb|bestil|reservér)/u.test(s))return 'ticket';
  if(/\b(?:add to (?:my |your |the )?(?:bag|cart|basket)|tilføj til (?:kurv|pose)|læg i (?:kurv|pose))\b/u.test(s))return 'bag';
  if(/\b(?:listen|play (?:audio|track|song|sample|episode|album|beat|recording)|hear (?:the |a )?(?:song|preview|track)|lyt til|afspil|hør musik)\b/u.test(s) ||
      /^play (?:the |a )(?:audio|track|song|sample|episode|album|beat|recording)\b/u.test(s))return 'sound';
  if(/^(?:e-?mail|write (?:us|me|to)|send (?:a |an )?(?:message|e-?mail)|get in touch|contact\b|kontakt\b|besked |skriv|mail )/u.test(s))return 'letter';
  if(/\b(?:rooms?|suites?|værelser?|feriebolig\w*|ophold|accommodation|chalets?)\b/u.test(s))return 'door';
  if(/\b(?:availability|available dates|choose a date|book a (?:call|table|visit)|appointment|ledige datoer|vælg en dato|aftale\w*|ledig\w*|rejsedatoer|dato|bestil bord)\b/u.test(s))return 'date';
  if(/\b(?:gallery|photos?|photo album|prints|photographs|galleri|billeder|fotos|fotogalleri)\b/u.test(s))return 'stack';
}

export function buttonFit(kind,facts='',label=''){
  if(kind==='dashboard')return ()=>['solid','quiet','key'];
  const action=purpose(label), long=label.length>30;
  const s=facts.toLowerCase();
  const calm=/\b(?:quiet|calm|restrained|formal|lawyer\w*|legal|medical|insurance|hospital|clinic|clinical|accounting|rolig\w*|enkel\w*|praksis|klinik|advokatfirma)\b/u.test(s);
  const toy=/\b(?:kids|children|bakery|coffee|games?|spil\w*|børn\w*|kaffe|playful)\b/u.test(s);
  return ({family,id,shape}={})=>{
    const over=shape==='cover'||id==='cinema';
    const choices=['solid','cuff'];
    if(!over)choices.push('quiet');
    if(calm)return choices;
    if(kind==='software'||kind==='product'||family==='signal'||family==='objects')choices.push('key','cut');
    if(!over && !long && (kind==='portfolio'||kind==='place'||family==='photographic'||family==='type'))
      choices.push('oval','underline');
    if(family==='print'||family==='index'||kind==='portfolio')choices.push('print','fold');
    if(toy||family==='character')choices.push('cushion');
    if(family==='space'||family==='type')choices.push('cut');
    if(!family && kind==='site')choices.push('print','fold','cut');
    if(over && (kind==='place'||family==='photographic'))choices.push('print','fold','key');
    if(!long&&!action){
      if(kind==='portfolio'||family==='photographic'||family==='space')choices.push('iris');
      if(family==='print'||family==='signal'||family==='objects'||!family&&kind==='site')choices.push('splice');
      if(family==='type'||/\b(stage|theat(er|re)|concert|scene|koncert)\b/u.test(s))choices.push('curtain');
    }
    const distinct=[...new Set(choices)];
    if(action && !long)distinct.push(action,action);
    return distinct;
  };
}


export function proofAction(data,panes,label,purpose){
  const css=purpose(label)===data.button?data.css:data.css.replace(...data.pair);
  for(const {base}of panes)if(base.textContent!==css)base.textContent=css;
  return css;
}
