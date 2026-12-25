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

/* until-found is hidden too: there is no find-in-page reveal */
[inert] {
	pointer-events: none !important
}

[hidden] {
	display: none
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
	display:inline;
	font-weight:bold;
}

i, em, cite {
	display:inline;
	font-style:italic;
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

[dir=ltr], [dir=LTR] {
	direction: ltr;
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

br[clear="all"]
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

img {
	display: inline-block;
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

img[align="right"]
{
	float: right;
}

img[align="left"]
{
	float: left;
}

hr {
	display: block;
	margin-top: 0.5em;
	margin-bottom: 0.5em;
	margin-left: auto;
	margin-right: auto;
	border-style: inset;
	border-width: 1px
}


table {
	display: table;
	box-sizing: border-box;
	border-collapse: separate;
	border-spacing: 2px;
	text-indent: initial;
	border-top-color:gray;
	border-left-color:gray;
	border-bottom-color:black;
	border-right-color:black;
}

tbody, tfoot, thead {
	display:table-row-group;
	vertical-align:middle;
}

tr {
	display: table-row;
	vertical-align: inherit;
	border-color: inherit;
}

td, th {
	display: table-cell;
	vertical-align: inherit;
	border-width:1px;
	padding:1px;
}

th {
	font-weight: bold;
	text-align: center;
}

table[border] {
	border-style:solid;
}

table[border^="0"] {
	border-style:none;
}

table[border] td, table[border] th {
	border-style:solid;
	border-top-color:black;
	border-left-color:black;
	border-bottom-color:gray;
	border-right-color:gray;
}

table[border^="0"] td, table[border^="0"] th {
	border-style:none;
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

ul ul, ol ul {
	list-style-type: circle;
}

ol ol ul, ol ul ul, ul ol ul, ul ul ul {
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

ol ul, ul ol, ul ul, ol ol {
	margin-top: 0;
	margin-bottom: 0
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
	display: none;
}

input, textarea, keygen, select, button, isindex {
	margin: 0em;
	color: initial;
	line-height: normal;
	text-transform: none;
	text-indent: 0;
	text-shadow: none;
	display: inline-block;
}
input[type="hidden"] {
	display: none;
}

iframe {
	border: 2px inset;
}

input::placeholder, textarea::placeholder {
	color: #757575;
}

input:not([type]), input[type="text"], input[type="email"], input[type="search"], input[type="password"],
input[type="tel"], input[type="url"], input[type="number"], input[type="date"], input[type="time"],
input[type="month"], input[type="week"], input[type="datetime-local"], textarea {
	border: 1px solid #767676;
	border-radius: 2px;
	padding: 1px 2px;
	background-color: white;
	color: black;
	font-family: Arial, sans-serif;
	font-size: 13.3333px;
	width: 147px;
	overflow: hidden;
	cursor: text;
	/* a long value is cut, not wrapped */
	white-space: pre;
}
textarea {
	font-family: monospace;
	white-space: pre-wrap;
	width: 176px;
	padding: 2px;
	overflow: auto;
	resize: both;
}
input[type="file"] {
	color: black;
	font-family: Arial, sans-serif;
	font-size: 13.3333px;
	white-space: pre;
	cursor: default;
}
button, input[type="submit"], input[type="button"], input[type="reset"] {
	border: 1px solid #767676;
	border-radius: 2px;
	padding: 1px 6px;
	background-color: #efefef;
	color: black;
	font-family: Arial, sans-serif;
	font-size: 13.3333px;
	text-align: center;
	cursor: default;
	box-sizing: border-box;
}
select {
	border: 1px solid #767676;
	border-radius: 2px;
	padding: 1px 4px;
	background-color: #efefef;
	color: black;
	font-family: Arial, sans-serif;
	font-size: 13.3333px;
	white-space: nowrap;
	cursor: default;
	box-sizing: border-box;
}
/* el_control draws the box and mark when appearance is auto */
input[type="checkbox"], input[type="radio"] {
	cursor: default;
	box-sizing: border-box;
	width: 13px;
	height: 13px;
	margin: 3px 3px 3px 4px;
	padding: 0;
	border: initial;
	background-color: initial;
	vertical-align: middle;
}
/* drawn by el_control when appearance is auto */
input[type="range"] {
	width: 129px;
	height: 16px;
	margin: 2px;
	padding: 0;
	border: none;
	cursor: default;
}
input[type="range"]::-webkit-slider-thumb {
	width: 16px;
	height: 16px;
}
/* el_meter: the native look is internal boxes with hints; these style the bar with appearance: none or an author
   background or border, as in Chrome */
progress, meter {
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
label, input[type="color"], input[type="date"], input[type="time"], input[type="month"], input[type="week"],
input[type="datetime-local"], input:disabled, textarea:disabled {
	cursor: default;
}
area[href] {
	cursor: pointer;
}
input:disabled, textarea:disabled, select:disabled, button:disabled {
	color: #8e8e8e;
	background-color: #f5f5f5;
	border-color: #c0c0c0;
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
