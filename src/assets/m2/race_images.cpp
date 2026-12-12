#include "assets/m2/race_images.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <tuple>

#include "assets/file_ids.h"
#include "core/ascii_case.h"

namespace hailstone::assets {

namespace {

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = ascii_lower(c);
    return out;
}

// A skin's file name without its folder and .blp, as race_visuals.txt shows it.
std::string skin_name(std::string_view file) {
    const auto slash = file.find_last_of("\\/");
    std::string name(slash == std::string_view::npos ? file : file.substr(slash + 1));
    if (lowered(name).ends_with(".blp")) name.resize(name.size() - 4);
    return name;
}

std::string scale_text(float scale) {
    char s[32];
    std::snprintf(s, sizeof s, "%.2f", static_cast<double>(scale));
    return s;
}

// A skin as race_visuals.txt shows it, and its listed name's stem after it when it has one.
std::string skins_text(const CreatureLook& l, const ListedNames* names = nullptr) {
    std::string out;
    for (const std::string& s : l.skins) {
        if (s.empty()) continue;
        out += (out.empty() ? "" : ", ") + skin_name(s);
        if (const std::string listed = listed_name(names, s); !listed.empty()) out += " (" + skin_name(listed) + ")";
    }
    return out;
}

// The model as its rows name it, and its listed name after it when it has one.
std::string model_text(const std::string& model, const ListedNames* names) {
    const std::string listed = listed_name(names, model);
    return listed.empty() ? model : model + " (" + listed + ")";
}

// A row's geosets as race_visuals.txt shows them: a 3.3.5 row's four bits a group ("0x21"), a newer row's variants
// ("103 202"); empty for none.
std::string geosets_text(const CreatureLook& l) {
    if (!l.geoset_ids.empty()) {
        std::string out;
        for (const std::uint16_t id : l.geoset_ids) out += (out.empty() ? "" : " ") + std::to_string(id);
        return out;
    }
    if (!l.geosets) return {};
    char g[32];
    std::snprintf(g, sizeof g, "0x%x", l.geosets);
    return g;
}

std::string displays_text(const RaceImage& image) {
    std::string out;
    for (const CreatureLook& l : image.rows) out += (out.empty() ? "" : ", ") + std::to_string(l.display);
    return out;
}

// Each scale the rows give, once, in their order.
std::string scales_text(const RaceImage& image) {
    std::vector<std::string> seen;
    for (const CreatureLook& l : image.rows) {
        std::string s = scale_text(l.scale);
        if (std::find(seen.begin(), seen.end(), s) == seen.end()) seen.push_back(std::move(s));
    }
    std::string out;
    for (const std::string& s : seen) out += (out.empty() ? "" : ", ") + s;
    return out;
}

std::string html(std::string_view text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out += c;
        }
    }
    return out;
}

} // namespace

std::string listed_name(const ListedNames* names, std::string_view file) {
    if (!names) return {};
    const auto id = file_id_of(file);
    if (!id) return {};
    const auto it = names->find(*id);
    return it == names->end() ? std::string() : it->second;
}

std::vector<RaceImage> race_images(const std::vector<CreatureLook>& rows) {
    // By model (any case), then its looks in the order of their first rows.
    std::map<std::string, std::vector<RaceImage>> by_model;
    // (model, skins, geosets), any case -> its index among its model's looks.
    std::map<std::tuple<std::string, std::array<std::string, 3>, std::uint32_t, std::vector<std::uint16_t>>, std::size_t>
        where;
    for (const CreatureLook& l : without_character_npcs(rows)) {
        const std::string model = lowered(l.model);
        std::array<std::string, 3> skins;
        for (std::size_t i = 0; i < skins.size(); ++i) skins[i] = lowered(l.skins[i]);
        const auto key = std::make_tuple(model, skins, l.geosets, l.geoset_ids);
        auto& looks = by_model[model];
        if (const auto it = where.find(key); it != where.end()) {
            looks[it->second].rows.push_back(l);
            continue;
        }
        where.emplace(key, looks.size());
        looks.push_back(RaceImage{l.model, {l}, "images/" + std::to_string(l.display) + ".jpg"});
    }
    std::vector<RaceImage> out;
    for (auto& [model, looks] : by_model)
        for (RaceImage& image : looks) out.push_back(std::move(image));
    return out;
}

std::string race_image_comment(const RaceImage& image, const ListedNames* names) {
    std::string out = "creaturedisplay: " + displays_text(image) + "\n";
    out += "model: " + model_text(image.model, names) + "\n";
    out += "scale: " + scales_text(image) + "\n";
    if (!image.rows.empty()) {
        if (const std::string skins = skins_text(image.rows.front(), names); !skins.empty())
            out += "skins: " + skins + "\n";
        if (const std::string g = geosets_text(image.rows.front()); !g.empty()) out += "geosets: " + g + "\n";
    }
    out += "drawn by Hailstone (m2races --images, hailstone --model-batch)";
    return out;
}

std::vector<LookJob> race_image_jobs(const std::vector<RaceImage>& images, const ListedNames* names) {
    std::vector<LookJob> jobs;
    jobs.reserve(images.size());
    for (const RaceImage& image : images)
        if (!image.rows.empty())
            jobs.push_back(LookJob{image.rows.front().display, image.file, race_image_comment(image, names)});
    return jobs;
}

std::string race_images_index(const std::vector<RaceImage>& images, const ListedNames* names) {
    std::string out = R"(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Race images</title>
<style>
:root { color-scheme: light dark; --bg: #f4f4f2; --fg: #1d1d1b; --muted: #6b6b66; --card: #ffffff; --line: #d9d9d4; }
@media (prefers-color-scheme: dark) {
  :root { --bg: #1b1c1e; --fg: #e8e8e4; --muted: #9a9a94; --card: #26272a; --line: #3a3b3f; }
}
* { box-sizing: border-box; }
body { margin: 0; padding: 16px; background: var(--bg); color: var(--fg); font: 14px/1.4 system-ui, sans-serif; }
header { position: sticky; top: 0; background: var(--bg); padding: 8px 0 12px; z-index: 1; }
h1 { font-size: 20px; margin: 0 0 8px; }
input { width: 100%; max-width: 480px; padding: 8px 10px; font: inherit; color: inherit; background: var(--card);
        border: 1px solid var(--line); border-radius: 6px; }
#count { color: var(--muted); margin-left: 8px; }
section { margin: 20px 0; }
h2 { font-size: 14px; font-weight: 600; margin: 0 0 8px; overflow-wrap: anywhere; }
.grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(200px, 1fr)); gap: 12px; }
figure { margin: 0; background: var(--card); border: 1px solid var(--line); border-radius: 8px; overflow: hidden; }
figure img { display: block; width: 100%; aspect-ratio: 1; object-fit: contain; background: #4a4d52; cursor: zoom-in; }
figure.missing img { display: none; }
figure.missing::before { content: "not drawn yet"; display: flex; aspect-ratio: 1; align-items: center;
                         justify-content: center; color: var(--muted); }
figcaption { padding: 8px 10px; font-size: 12px; overflow-wrap: anywhere; }
figcaption b { font-size: 13px; }
figcaption span { display: block; color: var(--muted); }
.hidden { display: none; }
#zoom { position: fixed; inset: 0; z-index: 2; display: none; flex-direction: column; align-items: center;
        justify-content: center; gap: 10px; padding: 16px; background: rgba(0, 0, 0, 0.85); color: #e8e8e4;
        cursor: zoom-out; }
#zoom.open { display: flex; }
#zoom .row { display: flex; align-items: center; gap: 12px; max-width: 100%; }
#zoom .nav { flex: none; width: 48px; height: 96px; padding: 0; border: none; border-radius: 8px; font-size: 44px;
             line-height: 1; color: #e8e8e4; background: rgba(255, 255, 255, 0.12); cursor: pointer; }
#zoom .nav:hover, #zoom .nav:focus-visible { background: rgba(255, 255, 255, 0.28); outline: none; }
#zoom img { width: min(1024px, calc(100vw - 152px), calc(100vh - 120px)); height: auto; aspect-ratio: 1; object-fit: contain;
            background: #4a4d52; border-radius: 6px; image-rendering: auto; }
#zoom p { margin: 0; text-align: center; font-size: 13px; overflow-wrap: anywhere; max-width: 900px; }
#zoom p span { display: block; color: #b0b0aa; }
#zoom .hint { font-size: 12px; color: #8a8a84; }
#zoom.undrawn img { visibility: hidden; }
#zoom.undrawn #zoom-text::before { content: "not drawn yet"; display: block; font-weight: 600; }
</style>
</head>
<body>
<header>
<h1>Race images</h1>
<input id="find" type="search" placeholder="Find by model, row, skin or scale" autocomplete="off">
<span id="count"></span>
</header>
<main>
)";
    std::size_t at = 0;
    while (at < images.size()) {
        const std::string model = lowered(images[at].model);
        out += "<section>\n<h2>" + html(model_text(images[at].model, names)) + "</h2>\n<div class=\"grid\">\n";
        for (; at < images.size() && lowered(images[at].model) == model; ++at) {
            const RaceImage& image = images[at];
            if (image.rows.empty()) continue;
            const std::string rows = displays_text(image);
            const std::string skins = skins_text(image.rows.front(), names);
            const std::string find =
                lowered(model_text(image.model, names) + " " + rows + " " + skins + " " + scales_text(image));
            out += "<figure data-find=\"" + html(find) + "\"><img loading=\"lazy\" src=\"" + html(image.file) +
                   "\" alt=\"creaturedisplay " + html(rows) + "\" onerror=\"this.parentNode.classList.add('missing')\">";
            out += "<figcaption><b>creaturedisplay " + html(rows) + "</b>";
            out += "<span>scale " + html(scales_text(image)) + "</span>";
            if (!skins.empty()) out += "<span>skins " + html(skins) + "</span>";
            if (const std::string g = geosets_text(image.rows.front()); !g.empty())
                out += "<span>geosets " + html(g) + "</span>";
            out += "</figcaption></figure>\n";
        }
        out += "</div>\n</section>\n";
    }
    out += R"(</main>
<div id="zoom" role="dialog" aria-modal="true" aria-label="Picture">
<div class="row"><button class="nav" id="zoom-prev" type="button" aria-label="Previous picture">&#8249;</button><img alt=""><button class="nav" id="zoom-next" type="button" aria-label="Next picture">&#8250;</button></div>
<p id="zoom-text"></p>
<p class="hint">click or Esc to close; the arrows (or the arrow keys) for the previous and next picture</p>
</div>
<script>
const find = document.getElementById('find');
const count = document.getElementById('count');
const cards = Array.from(document.querySelectorAll('figure'));
const sections = Array.from(document.querySelectorAll('section'));
function filter() {
  const words = find.value.toLowerCase().split(/\s+/).filter(Boolean);
  let shown = 0;
  for (const card of cards) {
    const text = card.dataset.find;
    const on = words.every(w => text.includes(w));
    card.classList.toggle('hidden', !on);
    if (on) shown++;
  }
  for (const s of sections) s.classList.toggle('hidden', !s.querySelector('figure:not(.hidden)'));
  count.textContent = shown + ' of ' + cards.length;
}
find.addEventListener('input', filter);
filter();

// Click a picture to see it twice its size (1024 pixels), as far as the window allows; the arrows step through the pictures the search shows.
const zoom = document.getElementById('zoom');
const zoomImage = zoom.querySelector('img');
const zoomText = document.getElementById('zoom-text');
let current = null;
function show(card) {
  current = card;
  const img = card.querySelector('img');
  zoom.classList.remove('undrawn');
  zoomImage.onerror = () => zoom.classList.add('undrawn'); // a picture not drawn yet (or not scrolled to before)
  zoomImage.src = img.src;
  zoomImage.alt = img.alt;
  const model = card.closest('section').querySelector('h2').textContent;
  zoomText.innerHTML = card.querySelector('figcaption').innerHTML + '<span>' + model.replace(/[&<>]/g,
    c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;'}[c])) + '</span>';
  zoom.classList.add('open');
}
function close() {
  zoom.classList.remove('open');
  current = null;
}
function step(by) {
  if (!current) return;
  const shown = cards.filter(c => !c.classList.contains('hidden') && !c.classList.contains('missing'));
  const at = shown.indexOf(current);
  if (at < 0 || !shown.length) return;
  show(shown[(at + by + shown.length) % shown.length]);
}
for (const card of cards) {
  card.querySelector('img').addEventListener('click', () => show(card));
}
// The buttons step without closing (a click anywhere else closes).
for (const [id, by] of [['zoom-prev', -1], ['zoom-next', 1]])
  document.getElementById(id).addEventListener('click', e => { e.stopPropagation(); step(by); });
zoom.addEventListener('click', close);
document.addEventListener('keydown', e => {
  if (!current) return;
  if (e.key === 'Escape') close();
  else if (e.key === 'ArrowRight') { step(1); e.preventDefault(); }
  else if (e.key === 'ArrowLeft') { step(-1); e.preventDefault(); }
});
</script>
</body>
</html>
)";
    return out;
}

} // namespace hailstone::assets
