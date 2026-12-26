

import './help.mjs';
import { weightBand } from './style-type.mjs';

const designs = {


  condensed: ['Anybody', [490,610,720], [-10,-5,0], 1.04, [75,78,79]],
  stacked: ['Anybody', [480,595,730], [-18,-15,-12], 1.04],
  wide: ['Anybody', [390,515,700], [-40,-40,-30], 1.04, [129,123,116]],
  rounded: ['Bricolage Grotesque', [420,575,740], [-35,-30,-25], 1.02],
  poster: ['Anton', [400], [0], 1.1],
  contrast: ['Tenor Sans', [400], [-20], 1.08],
  geometric: ['Jost', [385,480,640], [0,0,0], 1.02],
  serif: ['Newsreader', [400], [0], 1.07]
};

export const displays = Object.keys(designs);
export function displayFace(role, type) {
  if (!displays.includes(role)) throw Error('Unknown headline style.');
  const [family,weights,gaps,leading,widths] = designs[role];
  const i = weights.length === 1 ? 0 : (weightBand(type) || 2) - 1;
  return { role, family, weight:weights[i], tracking:gaps[i]/1000, leading,
    ...(widths && { width:widths[i] }) };
}

export function withDisplay(type, role) {
  if (!role) return type;
  const display = displayFace(role, type);
  const { family, weight, tracking, width } = display;
  const trial=role==='stacked'?' base. Fit two words with --title or two lines with --words. Keep the fitted CSS.':
    (width?', width '+width+'%':'')+(tracking?', '+tracking+'em':', native spacing')+'.';
  const note=family+' '+weight+trial+' Menu '+type.family+' '+type.menu+'.';
  return { ...type, display, note };
}


function latin(text) {
  return !/[^\u0020-\u007e\u00a0-\u00a3\u00a5-\u00ac\u00ae-\u00ffŒœı–—‘’‚“”„•…‹›€™−\n]/u.test(text.normalize('NFC'));
}

export function lettering(kind, facts, { type, media, display, title }) {
  const skip = !type || media === 'type' || kind === 'dashboard';
  if (display !== undefined && (skip || !['same',...displays].includes(display)))
    throw Error('Use --display same, '+displays.join(', ')+' with --type on public pages without supplied type.');
  if (skip || display === 'same') return;
  const fractions=/[¹²³¼½¾−]/u.test(title);
  if (title && (!latin(title) || (display==='contrast' && fractions))) {
    if (display) throw Error('This Latin display font lacks a character. Omit --display and check your own font.');
    return;
  }
  if (display) return () => [display];

  const subject = facts.normalize('NFC').toLowerCase();
  const urgent = /\b(?:race|racing|sport\w*|football|soccer|basketball|baseball|rugby|tennis|hockey|fodbold|cycle|cycling|cykel\w*|bikes?|running|løb|marathon|skate\w*|streetwear|sneakers?|shoes?|sko|footwear|festival\w*|posters?|plakat\w*|concerts?|koncert\w*|gig|band|album|tour dates|theatre|theater|scene)\b/u.test(subject);
  const friendly = /\b(?:toys?|playful|bakery|bageri|bread|brød|coffee|kaffe|cooking|madlavning|kitchen|køkken|recipes?|opskrift\w*|children|børn|kids|games?|spil|illustrat\w*|friendly|cartoon\w*|pastry|cafe|lær|skole)\b/u.test(subject);
  const formal = /\b(?:formal|lawyer\w*|legal|medical|insurance|hospital|clinic|clinical|accounting|advokat|juridisk|læge|forsikring|klinik|revision|praksis)\b/u.test(subject);
  const quiet = /\b(?:quiet|calm|restrained|rolig\w*|enkel\w*)\b/u.test(subject);
  const place = (kind==='place' && /\b(?:rooms?|værelser?)\b/u.test(subject)) || /\b(?:guest\s?house\w*|lodg(?:e|ing)s?|hotels?|inn|chalets?|cabins?|retreats?|gardens?|guest rooms?|gæstehus|gæsteværelse|hytte\w*|ophold|have|ferie(?:hus|bolig|lejlighed|værelse))\b/u.test(subject);
  const detail = /\b(?:perfume|weddings?|jewell?ery|ceramics?|florist\w*|flowers?|textiles?|interiors?|furniture|wines?|fine art|smykker|keramik|møbler?\w*|blomster?\w*|bryllup\w*)\b/u.test(subject);
  const studio = kind!=='software' && /\b(?:architect\w*|photograph(?:y|ers?)|photo(?:journal\w*| essay| studio| editor)|(?:art|design|type|dance) studio|art galler\w*|editorial|magazines?|exhibition\w*|fashion|museum\w*|dance|rhythm|arkitekt\w*|fotograf\w*|fotostudie|billedredaktion|galleri\w*|udstilling\w*|modesign|dans\w*)\b/u.test(subject);
  const length = title?.trim().length;
  const longest = title ? Math.max(...title.split(/\s+/).map(w=>w.length)) : 0;
  const short = length ? length <= 22 && longest <= 10 : false;
  const pair=length && length<=26 && /^(?:[\p{Letter}\p{Number}’-]{3,10} [\p{Letter}\p{Number}’-]{3,10}|.{3,14}\n.{3,14})$/u.test(title.normalize('NFC'));
  const long = length > 52;
  const dense = media === 'ui' || media === 'data';

  return ({ family, shape, id }) => {


    if (id === 'threshold' || long || formal || dense) return [];
    const small = !length || length <= 34;
    const portrait = family === 'photographic' || family === 'space';
    const refined = small && !urgent && !fractions && (place || detail || (studio && portrait));
    const geometric = studio && !urgent;
    if (quiet && !refined && !geometric) return [];
    const playful = friendly || family === 'character';
    const print = family === 'print' || family === 'type';
    const broad = ['cover','cap','caption','center','type','spread'].includes(shape);
    const narrow = ['bracket','axis','side','column','inset','offset'].includes(shape);
    const pool = [null,null];
    if (refined) pool.push('contrast');
    if (geometric) pool.push('geometric');
    if (quiet) return pool.slice(1);
    if (urgent || print || (narrow && !refined) || longest >= 10) pool.push('condensed');
    if (short && broad && !(place && refined)) pool.push('wide');
    if (pair && kind!=='software' && (['broadside','playbill','manifest'].includes(id) ||
        ((urgent || studio) && ['cutout','register','stencil'].includes(id)))) pool.push('stacked');
    if (urgent || id === 'broadside' || id === 'playbill') pool.push('poster');
    if (playful || ['objects','index','signal'].includes(family)) pool.push('rounded');
    if (playful || urgent || refined || geometric) pool.shift();
    return pool.some(Boolean) ? pool : [];
  };
}
