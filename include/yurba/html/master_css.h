#ifndef YURBA_HTML_MASTER_CSS_H
#define YURBA_HTML_MASTER_CSS_H

namespace yurba::html
{
	const char* const master_css = R"##(


html {
	display: block;
}

head {
	display: none
}

meta {
	display: none
}

title {
	display: none
}

link {
	display: none
}

source {
	display: none
}

template {
	display: none
}

area, base, basefont, datalist, noembed, noframes, param {
	display: none
}

frame, frameset {
	display: block
}

/* until-found is hidden too: there is no find-in-page reveal */
[inert] {
	pointer-events: none !important
}

[hidden] {
	display: none
}
embed[hidden] {
	display: inline;
	width: 0;
	height: 0;
}

[popover]:not(svg) {
	position: fixed;
	top: 0;
	right: 0;
	bottom: 0;
	left: 0;
	width: fit-content;
	height: fit-content;
	margin: auto;
	border: solid;
	padding: 0.25em;
	overflow: auto;
	color: black;
	background-color: white;
}

[popover]:not(svg):not(:popover-open):not(dialog[open]) {
	display: none
}

:popover-open {
	z-index: 2147483646
}

slot {
	display: contents
}

dialog {
	position: absolute;
	left: 0;
	right: 0;
	width: fit-content;
	height: fit-content;
	margin: auto;
	border: solid;
	padding: 1em;
	background-color: white;
	color: black;
}

dialog:not([open]):not(:popover-open) {
	display: none
}

dialog:modal {
	position: fixed;
	top: 0;
	bottom: 0;
	max-width: calc(100% - 6px - 2em);
	max-height: calc(100% - 6px - 2em);
	overflow: auto;
	z-index: 2147483647;
}

/* set on the root while another element is fullscreen: the page has no scrollbars then */
:root:-webkit-full-screen-ancestor {
	overflow: hidden !important;
}
:not(:root):fullscreen {
	object-fit: contain;
	position: fixed !important;
	top: 0 !important;
	right: 0 !important;
	bottom: 0 !important;
	left: 0 !important;
	margin: 0 !important;
	box-sizing: border-box !important;
	min-width: 0 !important;
	max-width: none !important;
	min-height: 0 !important;
	max-height: none !important;
	width: 100% !important;
	height: 100% !important;
	transform: none !important;
	z-index: 2147483647 !important;
}
:not(:root):fullscreen::backdrop {
	display: block;
	position: fixed;
	top: 0;
	right: 0;
	bottom: 0;
	left: 0;
	z-index: 2147483647;
	background: black;
}

/* the ::backdrop box is inserted before the dialog */
dialog::backdrop {
	display: block;
	position: fixed;
	top: 0;
	right: 0;
	bottom: 0;
	left: 0;
	z-index: 2147483647;
	background: rgba(0, 0, 0, 0.1);
}

:popover-open::backdrop {
	display: block;
	position: fixed;
	top: 0;
	right: 0;
	bottom: 0;
	left: 0;
	z-index: 2147483647;
	background: transparent;
	pointer-events: none !important;
}

/* scripts are enabled */
noscript {
	display: none
}

style {
	display: none
}

script {
	display: none
}

body {
	display:block;
	margin:8px;
}

p {
	display:block;
	margin-top:1em;
	margin-bottom:1em;
}

b, strong {
	font-weight: bolder;
}

i, em, cite, dfn, var {
	font-style: italic;
}

mark {
	background-color: yellow;
	color: black;
}

nobr {
	white-space: nowrap;
}

marquee {
	display: inline-block;
	width: -webkit-fill-available;
	overflow: hidden;
	white-space: nowrap;
	text-align: initial;
}
marquee[direction="up"], marquee[direction="down"] {
	white-space: normal;
}

[contenteditable=""], [contenteditable="true"], [contenteditable="plaintext-only"] {
	overflow-wrap: break-word;
}
[contenteditable="plaintext-only"] {
	white-space: pre-wrap;
}

[draggable="true"] {
	user-select: none;
}

q::before {
	content: open-quote;
}

q::after {
	content: close-quote;
}

ins, u {
	text-decoration:underline
}

del, s, strike {
	text-decoration:line-through
}

[dir=rtl], [dir=RTL] {
	direction: rtl;
}

[dir=ltr], [dir=LTR], [dir=auto], [dir=AUTO], bdi {
	direction: ltr;
}

[dir], bdi, output {
	unicode-bidi: isolate;
}

bdo, bdo[dir] {
	unicode-bidi: isolate-override;
}

:is(pre, textarea):is([dir=auto], [dir=AUTO]) {
	unicode-bidi: plaintext;
}

:is([dir=auto], [dir=AUTO], bdi):dir(rtl) {
	direction: rtl;
}

center
{
	text-align:-webkit-center;
	display:block;
}

a:link
{
	text-decoration: underline;
	color: #00e;
	cursor: pointer;
}

h1, h2, h3, h4, h5, h6, div {
	display:block;
}

h1 {
	font-weight:bold;
	margin-top:0.67em;
	margin-bottom:0.67em;
	font-size: 2em;
}

h2 {
	font-weight:bold;
	margin-top:0.83em;
	margin-bottom:0.83em;
	font-size: 1.5em;
}

h3 {
	font-weight:bold;
	margin-top:1em;
	margin-bottom:1em;
	font-size:1.17em;
}

h4 {
	font-weight:bold;
	margin-top:1.33em;
	margin-bottom:1.33em
}

h5 {
	font-weight:bold;
	margin-top:1.67em;
	margin-bottom:1.67em;
	font-size:.83em;
}

h6 {
	font-weight:bold;
	margin-top:2.33em;
	margin-bottom:2.33em;
	font-size:.67em;
}

br {
	display:inline-block;
}

br[clear="all"], br[clear="both"]
{
	clear:both;
}

br[clear="left"]
{
	clear:left;
}

br[clear="right"]
{
	clear:right;
}

span {
	display:inline
}

video {
	object-fit: contain;
	overflow: clip;
}
audio:not([controls]) {
	display: none !important;
}
track {
	display: none
}

hr {
	display: block;
	overflow: hidden;
	margin-top: 0.5em;
	margin-bottom: 0.5em;
	margin-left: auto;
	margin-right: auto;
	border-style: inset;
	border-width: 1px;
	color: gray;
}

fieldset {
	display: block;
	min-inline-size: min-content;
	margin-inline: 2px;
	padding-block: 0.35em 0.625em;
	padding-inline: 0.75em;
	border: 2px groove #f0f0f0;
}

legend {
	display: block;
	padding-inline: 2px;
}


table {
	display: table;
	box-sizing: border-box;
	border-collapse: separate;
	border-spacing: 2px;
	text-indent: initial;
}

tbody, tfoot, thead {
	display: table-row-group;
	vertical-align: middle;
	border-color: inherit;
}

thead {
	display: table-header-group;
}

tfoot {
	display: table-footer-group;
}

tr {
	display: table-row;
	vertical-align: inherit;
	border-color: inherit;
}

td, th {
	display: table-cell;
	vertical-align: inherit;
	padding:1px;
}

/* -internal-center: center unless the row or the table is aligned */
th {
	font-weight: bold;
	text-align: -internal-center;
}

table[border] {
	border-style: outset;
}

table[border^="0"] {
	border-style: none;
}

table[border] > tr > td,
table[border] > tr > th,
table[border] > :is(thead, tbody, tfoot) > tr > td,
table[border] > :is(thead, tbody, tfoot) > tr > th {
	border: 1px inset;
}

table[border][bordercolor] {
	border-style: solid;
}

table[border][bordercolor] > tr > td,
table[border][bordercolor] > tr > th,
table[border][bordercolor] > :is(thead, tbody, tfoot) > tr > td,
table[border][bordercolor] > :is(thead, tbody, tfoot) > tr > th {
	border-style: solid;
	border-color: inherit;
}

table[border^="0"] > tr > td,
table[border^="0"] > tr > th,
table[border^="0"] > :is(thead, tbody, tfoot) > tr > td,
table[border^="0"] > :is(thead, tbody, tfoot) > tr > th {
	border: none;
}

/* the lines between the cells */
table:is([rules="none"], [rules="groups"], [rules="rows"], [rules="cols"], [rules="all"]) {
	border-collapse: collapse;
}
table:is([rules="none"], [rules="groups"], [rules="rows"], [rules="cols"], [rules="all"]):not([border]) {
	border-style: hidden;
}
table[rules] > :is(thead, tbody, tfoot) > tr > td,
table[rules] > :is(thead, tbody, tfoot) > tr > th {
	border: none;
}
table[rules="all"] > :is(thead, tbody, tfoot) > tr > td,
table[rules="all"] > :is(thead, tbody, tfoot) > tr > th {
	border: 1px solid;
	border-color: inherit;
}
table[rules="rows"] > :is(thead, tbody, tfoot) > tr > td,
table[rules="rows"] > :is(thead, tbody, tfoot) > tr > th {
	border-width: 1px 0;
	border-style: solid none;
	border-color: inherit;
}
table[rules="cols"] > :is(thead, tbody, tfoot) > tr > td,
table[rules="cols"] > :is(thead, tbody, tfoot) > tr > th {
	border-width: 0 1px;
	border-style: none solid;
	border-color: inherit;
}
table[rules="groups"] > thead, table[rules="groups"] > tbody, table[rules="groups"] > tfoot {
	border-width: 1px 0;
	border-style: solid none;
}
table[rules="groups"] > colgroup {
	border-width: 0 1px;
	border-style: none solid;
}

/* the sides of the table's own border */
table[frame] {
	border-width: 1px;
}
table[frame="void"] {
	border-style: hidden;
}
table[frame="above"] {
	border-style: solid hidden hidden hidden;
}
table[frame="below"] {
	border-style: hidden hidden solid hidden;
}
table[frame="hsides"] {
	border-style: solid hidden;
}
table[frame="vsides"] {
	border-style: hidden solid;
}
table[frame="lhs"] {
	border-style: hidden hidden hidden solid;
}
table[frame="rhs"] {
	border-style: hidden solid hidden hidden;
}
table[frame="box"], table[frame="border"] {
	border-style: solid;
}

table[align=left] {
   float: left;
}

table[align=right] {
   float: right;
}

table[align=center] {
   margin-left: auto;
   margin-right: auto;
}

caption {
	display: table-caption;
	text-align: -webkit-center;
}
caption[align="bottom"] {
	caption-side: bottom;
}

colgroup {
	display: table-column-group;
}

col {
	display: table-column;
}

td[nowrap], th[nowrap] {
	white-space:nowrap;
}

tt, code, kbd, samp {
	font-family: monospace
}

pre, xmp, plaintext, listing {
	display: block;
	font-family: monospace;
	white-space: pre;
	margin: 1em 0
}
pre[wrap] {
	white-space: pre-wrap;
}

ul, menu, dir {
	display: block;
	list-style-type: disc;
	margin-block: 1em;
	margin-inline: 0;
	padding-inline-start: 40px
}

ol {
	display: block;
	list-style-type: decimal;
	margin-block: 1em;
	margin-inline: 0;
	padding-inline-start: 40px
}

li {
	text-align: match-parent;
	display: list-item;
}

/* The right-hand tags apart: the rules are looked up by them. For ul and ol the ancestors too: a plain tag among them is
   looked for at once, an :is() by a walk up to the root. */
ul ul, ol ul, menu ul, dir ul, :is(ul, ol, menu, dir) menu, :is(ul, ol, menu, dir) dir {
	list-style-type: circle;
}

:is(ul, ol, menu, dir) ul ul, :is(ul, ol, menu, dir) ol ul, :is(ul, ol, menu, dir) menu ul, :is(ul, ol, menu, dir) dir ul,
:is(ul, ol, menu, dir) :is(ul, ol, menu, dir) menu, :is(ul, ol, menu, dir) :is(ul, ol, menu, dir) dir {
	list-style-type: square;
}

dd {
	display: block;
	margin-inline-start: 40px;
}

dl {
	display: block;
	margin-top: 1em;
	margin-bottom: 1em;
	margin-left: 0;
	margin-right: 0;
}

dt {
	display: block;
}

ul ul, ol ul, menu ul, dir ul, dl ul, ul ol, ol ol, menu ol, dir ol, dl ol, :is(ul, ol, menu, dir, dl) menu,
:is(ul, ol, menu, dir, dl) dir, :is(ul, ol, menu, dir, dl) dl {
	margin-block: 0;
}

blockquote {
	display: block;
	margin-top: 1em;
	margin-bottom: 1em;
	margin-left: 40px;
	margin-right: 40px;
}

details {
	display: block;
}
summary {
	display: block;
}
details > summary:first-of-type {
	display: list-item;
	counter-increment: list-item 0;
	list-style-position: inside;
	list-style-type: disclosure-closed;
}
details[open] > summary:first-of-type {
	list-style-type: disclosure-open;
}
details:not([open]) > :not(summary:first-of-type) {
	display: none;
}

form {
	display: block;
	margin-top: 0em;
}

option {
	display: block;
	min-height: 1.2em;
	padding: 0 2px 1px;
	font-weight: normal;
	white-space: nowrap;
}
optgroup {
	display: block;
	font-weight: bold;
}
/* a drop-down list shows one option in a box of its own (document::add_field_text) */
select option, select optgroup {
	display: none;
}
select option {
	min-width: 24px;
	min-height: 24px;
}
select optgroup {
	white-space: normal;
}

input, textarea, keygen, select, button, isindex {
	appearance: auto;
	margin: 0em;
	color: initial;
	line-height: normal;
	text-transform: none;
	text-indent: 0;
	text-align: start;
	text-shadow: none;
	display: inline-block;
}
input {
	font-family: Arial;
	font-size: 13.3333px;
}
input[type="hidden"] {
	display: none;
	appearance: none;
	cursor: default;
}
input[type="image"] {
	appearance: none;
	cursor: pointer;
}

iframe {
	border: 2px inset;
}

input::placeholder, textarea::placeholder {
	color: #757575;
}

/* html_tag::draw_native_look draws another look of fields, lists and buttons until the author styles the background or the
   border; el_control makes the widths from the font */
input:not([type="hidden"], [type="checkbox"], [type="radio"], [type="range"], [type="color"], [type="file"], [type="image"],
          [type="submit"], [type="button"], [type="reset"]), textarea {
	border: 2px inset;
	border-color: light-dark(rgb(118, 118, 118), rgb(133, 133, 133));
	padding: 1px 2px;
	background-color: Field;
	color: FieldText;
	font-size: 13.3333px;
	overflow: hidden;
	cursor: text;
}
input[type="search"] {
	box-sizing: border-box;
}
input[type="date"], input[type="time"], input[type="month"], input[type="week"], input[type="datetime-local"] {
	padding: 0 0 0 1px;
	font-family: monospace;
	cursor: default;
}
input[type="date"] {
	width: calc(7.6em + 10px);
}
input[type="time"] {
	width: calc(4.425em + 10px);
}
input[type="month"] {
	width: calc(10.75em + 10px);
}
input[type="week"] {
	width: calc(12.4em + 10px);
}
input[type="datetime-local"] {
	width: calc(11.2em + 10px);
}
textarea {
	border-width: 1px;
	border-style: solid;
	font-family: monospace;
	white-space: pre-wrap;
	overflow-wrap: break-word;
	padding: 2px;
	overflow: auto;
	resize: both;
}
textarea[wrap="off" i] {
	white-space: pre;
}
input[type="file"] {
	color: black;
	white-space: pre;
	text-overflow: ellipsis;
	cursor: default;
}
/* el_control draws the colour */
input[type="color"] {
	box-sizing: border-box;
	width: 50px;
	height: 27px;
	padding: 1px 2px;
	border: 1px solid;
	border-color: light-dark(rgb(118, 118, 118), rgb(133, 133, 133));
	background-color: ButtonFace;
}
button, input[type="submit"], input[type="button"], input[type="reset"], input[type="file"]::file-selector-button {
	border: 2px outset ButtonBorder;
	padding: 1px 6px;
	background-color: ButtonFace;
	color: ButtonText;
	font-family: Arial;
	font-size: 13.3333px;
	text-align: center;
	cursor: default;
	box-sizing: border-box;
}
input[type="submit"], input[type="button"], input[type="reset"], input[type="file"]::file-selector-button {
	white-space: pre;
}
input[type="submit"], input[type="button"], input[type="reset"] {
	user-select: none;
}
input[type="file"]::file-selector-button {
	display: inline-block;
	margin-inline-end: 4px;
}
select {
	border: 1px solid;
	border-color: light-dark(rgb(118, 118, 118), rgb(133, 133, 133));
	padding: 0;
	background-color: Field;
	color: FieldText;
	font-family: Arial;
	font-size: 13.3333px;
	white-space: pre;
	cursor: default;
	box-sizing: border-box;
}
/* a list box: the options are its rows, el_control makes the height from their number */
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])) {
	border-radius: 2px;
	overflow: hidden scroll;
	white-space: nowrap;
	vertical-align: text-bottom;
}
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])) option {
	display: block;
	min-width: 0;
	min-height: 1.2em;
}
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])) option[label]:not([label=""])::before {
	content: attr(label);
}
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])) optgroup {
	display: block;
	white-space: nowrap;
}
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])) optgroup::before {
	content: attr(label);
	display: block;
	min-height: 1.2em;
	padding: 0 2px 1px;
}
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])) optgroup option {
	padding-inline-start: 20px;
}
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])) option:disabled, select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])) optgroup:disabled {
	color: light-dark(rgb(109, 109, 109), rgb(170, 170, 170));
}
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])) option:checked {
	color: light-dark(rgb(16, 16, 16), rgb(255, 255, 255));
	background-color: light-dark(rgb(206, 206, 206), rgb(84, 84, 84));
}
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])):focus option:checked {
	color: light-dark(rgb(255, 255, 255), rgb(59, 59, 59));
	background-color: light-dark(rgb(25, 103, 210), rgb(153, 200, 255));
}
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])):disabled option:checked, select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])) option:checked:disabled {
	color: light-dark(rgb(128, 128, 128), rgb(170, 170, 170));
	background-color: light-dark(rgb(206, 206, 206), rgb(84, 84, 84));
}
/* el_control draws the box and mark when appearance is auto, and puts the box on the baseline */
input[type="checkbox"], input[type="radio"] {
	cursor: default;
	box-sizing: border-box;
	width: 13px;
	height: 13px;
	margin: 3px 3px 3px 4px;
	padding: 0;
	border: initial;
	background-color: initial;
}
input[type="radio"] {
	margin: 3px 3px 0 5px;
}
/* drawn by el_control when appearance is auto */
input[type="range"] {
	width: 129px;
	height: 16px;
	margin: 2px;
	padding: 0;
	border: none;
	color: light-dark(rgb(16, 16, 16), rgb(255, 255, 255));
	cursor: default;
}
input[type="range"]::-webkit-slider-thumb {
	width: 16px;
	height: 16px;
}
/* el_meter: the native look is internal boxes with hints; these style the bar with appearance: none or an author
   background or border, as in Chrome */
progress, meter {
	appearance: auto;
	box-sizing: border-box;
	display: inline-block;
	height: 1em;
	vertical-align: -0.2em;
}
progress {
	width: 10em;
}
meter {
	width: 5em;
}
progress::-webkit-progress-bar {
	background-color: gray;
}
progress::-webkit-progress-value {
	background-color: green;
}
meter::-webkit-meter-bar {
	background: linear-gradient(to bottom, #ddd, #eee 20%, #ccc 45%, #ccc 55%, #ddd);
}
meter::-webkit-meter-optimum-value {
	background: linear-gradient(to bottom, #ad7, #cea 20%, #7a3 45%, #7a3 55%, #ad7);
}
meter::-webkit-meter-suboptimum-value {
	background: linear-gradient(to bottom, #fe7, #ffc 20%, #db3 45%, #db3 55%, #fe7);
}
meter::-webkit-meter-even-less-good-value {
	background: linear-gradient(to bottom, #f77, #fcc 20%, #d44 45%, #d44 55%, #f77);
}
@keyframes -yurba-progress-indeterminate {
	from { margin-left: -25%; }
	to { margin-left: 100%; }
}
label, input[type="color"], input:disabled, textarea:disabled {
	cursor: default;
}
area[href] {
	cursor: pointer;
}
input:disabled, textarea:disabled, select:disabled {
	color: light-dark(rgb(84, 84, 84), rgb(170, 170, 170));
	border-color: rgba(118, 118, 118, 0.3);
}
input:disabled, textarea:disabled {
	background-color: light-dark(rgba(239, 239, 239, 0.3), rgba(59, 59, 59, 0.3));
}
select:disabled {
	color: light-dark(rgb(109, 109, 109), rgb(170, 170, 170));
	opacity: 0.7;
}
button:disabled, input[type="submit"]:disabled, input[type="button"]:disabled, input[type="reset"]:disabled,
input[type="file"]:disabled::file-selector-button {
	color: light-dark(rgba(16, 16, 16, 0.3), rgba(255, 255, 255, 0.3));
	background-color: light-dark(rgba(239, 239, 239, 0.3), rgba(19, 1, 1, 0.3));
	border-color: light-dark(rgba(118, 118, 118, 0.3), rgba(195, 195, 195, 0.3));
}
input[type="file"]:disabled, input[type="range"]:disabled, input[type="image"]:disabled {
	background-color: transparent;
}
input[type="checkbox"]:disabled:checked, input[type="radio"]:disabled:checked {
	background-color: #a0c4ff;
	border-color: #a0c4ff;
}
/* Chrome's focus ring (html.css) */
:focus-visible {
	outline: auto 1px -webkit-focus-ring-color;
}
a:link:focus-visible {
	outline-offset: 1px;
}
input[type="checkbox"]:indeterminate {
	background-color: #0075ff;
	border-color: #0075ff;
}
input[type="checkbox"]:focus-visible, input[type="radio"]:focus-visible {
	outline-offset: 2px;
}
/* the option the keys move from (el_control::on_list_key) */
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])) option:focus-visible {
	outline-offset: -1px;
}
select:is([multiple], [size]:not([size=""], [size="0"], [size="1"])):not(:focus) option:focus-visible {
	outline: none;
}


article, aside, footer, header, hgroup, nav, section, main, search, address
{
	display: block;
}
address
{
	font-style: italic;
}

small {
	font-size: smaller
}

big {
	font-size: larger
}

sub {
	vertical-align: sub;
	font-size: smaller;
}

sup {
	vertical-align: super;
	font-size: smaller;
}

figure {
	display: block;
	margin-top: 1em;
	margin-bottom: 1em;
	margin-left: 40px;
	margin-right: 40px;
}

figcaption {
	display: block;
}

)##";
}
#endif // YURBA_HTML_MASTER_CSS_H
