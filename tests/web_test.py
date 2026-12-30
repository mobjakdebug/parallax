"""Exercise the actual local page and engine in Chromium (optional Playwright)."""

import argparse
from contextlib import contextmanager
import json
from pathlib import Path
import subprocess
import sys

from playwright.sync_api import sync_playwright, expect


ROOT = Path(__file__).resolve().parents[1]


@contextmanager
def server(engine):
    with subprocess.Popen([sys.executable, ROOT / 'web/server.py', '--port', '0', '--engine', engine],
                          stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True) as proc:
        try:
            yield proc.stdout.readline().strip().split()[-1]
        finally:
            proc.terminate()
            proc.wait(timeout=5)


def test(browser, url, screenshots, lite=False, five=False):
    page = browser.new_page(viewport={'width': 1380, 'height': 900}, permissions=['clipboard-read', 'clipboard-write'])
    errors = []
    page.on('pageerror', lambda e: errors.append(str(e)))
    page.set_default_timeout(8000)
    page.goto(url)
    find = page.locator
    sq = lambda name: find(f'[data-square="{name}"]')
    candidates = find('.candidate')
    expect(find('.sq')).to_have_count(64)
    expect(find('#board .piece')).to_have_count(32)
    expect(candidates).to_have_count(4)
    if screenshots:
        page.screenshot(path=screenshots / 'start.png', full_page=True)
    candidates.nth(1).click()
    expect(find('#arrows path')).to_have_count(1)
    find('[data-looks="1"]').click()
    danger = float(find('#detail b').last.inner_text().split()[0])
    find('[data-looks="12"]').click()
    assert float(find('#detail b').last.inner_text().split()[0]) <= danger
    find('#explain').click()
    expect(find('#example')).to_contain_text('12 looks')
    page.keyboard.press('Escape')
    find('#sampling').select_option('distinct')
    expect(find('[data-looks="6"]')).to_have_attribute('aria-pressed','true')
    find('#explain').click()
    expect(find('#example')).to_contain_text('6 distinct replies')
    page.keyboard.press('Escape')
    find('#sampling').select_option('independent')
    sq('e2').click()
    expect(find('.sq.target')).to_have_count(2)
    sq('e4').click()
    expect(find('#moves button')).to_have_count(2)
    expect(find('#status')).to_contain_text('Your turn')
    expect(find('#moves button').first).to_have_text('e4')
    find('#back').click()
    expect(find('#status')).to_contain_text('Reviewing')
    find('#last').click()
    expect(find('#status')).to_contain_text('Your turn')
    find('#flip').click()
    expect(find('.sq').first).to_have_attribute('data-square', 'h1')
    find('#undo').click()
    expect(find('#moves button')).to_have_count(0)
    find('#flip').click()
    level = find('#level')
    level.press('End')
    expect(find('#elo')).to_have_text('3200')
    expect(find('#unit')).to_contain_text('unverified')
    expect(find('#max')).to_be_checked()
    expect(find('#top')).to_contain_text('Full power')
    expect(find('.line')).to_have_count(4)
    # The full-power stop is separate from the saved human rating.
    page.reload()
    expect(level).to_have_value('3200')
    expect(find('.line')).to_have_count(4)
    find('#settings .toggle').click()
    expect(level).to_have_value('1500')
    expect(find('.pct')).to_have_count(4)
    # Pointer positions in the gap snap to a supported setting. The arrow
    # keys must also cross the gap without getting stuck at either end.
    level.click(position={'x': level.bounding_box()['width'] * .88, 'y': 9})
    expect(level).to_have_value('2800')
    expect(find('.pct')).to_have_count(4)
    level.press('ArrowRight')
    expect(level).to_have_value('3200')
    expect(find('#max')).to_be_checked()
    level.press('ArrowLeft')
    expect(find('#elo')).to_have_text('2800')
    expect(find('#max')).not_to_be_checked()
    expect(find('.pct')).to_have_count(4)
    find('#settings .toggle').click()
    expect(level).to_have_value('3200')
    expect(find('.line')).to_have_count(4)
    find('#analyze').click()
    expect(find('#analysis-settings')).to_be_visible()
    find('#time').select_option('5000')
    expect(find('.line')).to_have_count(4)
    expect(find('#status')).to_have_text('Analyzing')
    find('#time').select_option('250')
    expect(find('#arrows path')).to_have_count(1)
    sq('d2').drag_to(sq('d4'))
    expect(find('#moves button')).to_have_text('d4')
    sq('d7').focus()
    page.keyboard.press('Space')
    page.keyboard.press('ArrowDown')
    page.keyboard.press('ArrowDown')
    page.keyboard.press('Space')
    expect(find('#moves button')).to_have_count(2)
    expect(find('.line')).to_have_count(4)
    expect(find('#status')).to_have_text('White to move')
    if screenshots:
        page.screenshot(path=screenshots / 'analysis.png', full_page=True)
    before = find('#board').evaluate('el => [...el.children].map(s => s.ariaLabel)')
    find('.line').nth(1).click()
    find('#preview').click()
    expect(find('#at-ply')).to_contain_text('1/')
    expect(find('#undo')).to_be_disabled()
    find('#pv-next').click()
    expect(find('#at-ply')).to_contain_text('2/')
    assert before != find('#board').evaluate('el => [...el.children].map(s => s.ariaLabel)')
    expect(find('#moves button')).to_have_count(2)
    page.keyboard.press('ArrowLeft')
    expect(find('#at-ply')).to_contain_text('1/')
    page.keyboard.press('Escape')
    assert before == find('#board').evaluate('el => [...el.children].map(s => s.ariaLabel)')
    page.reload()
    expect(find('#moves button')).to_have_count(2)
    find('#position').click()
    find('#copy-pgn').click()
    assert '1. d4 d5 *' in page.evaluate('navigator.clipboard.readText()')
    find('#fen').fill('8/8/8/8/8/8/8/8 w - - 0 1')
    find('#load-position [type=submit]').click()
    expect(find('#fen-error')).to_contain_text('piece counts')
    find('#pgn-tab').click()
    find('#pgn').fill('1. d4 e5 2. Bh6 d4')
    find('#load-position [type=submit]').click()
    expect(find('#fen-error')).to_contain_text('ply 4')
    find('#pgn').fill('[Event "Test"]\n\n1.e4! e5 (1... c5 (1... e6) 2. Nf3) 2.Nf3 $1 Nc6 '
                      '3. Bb5 {Spanish} a6 4. Ba4 Nf6 5. O-O *')
    find('#load-position [type=submit]').click()
    expect(find('#moves button')).to_have_count(9)
    expect(find('#moves button').last).to_have_text('O-O')
    expect(sq('g1')).to_have_attribute('aria-label', 'g1, White king')
    find('#position').click()
    find('#copy-pgn').click()
    exported = page.evaluate('navigator.clipboard.readText()')
    assert '1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 4. Ba4 Nf6 5. O-O *' in exported
    find('#pgn-tab').click()
    find('#pgn').fill('[SetUp "1"]\n[FEN "8/8/8/1k6/8/5K2/1p6/8 b - - 0 80"]\n80...b1=Q 81. Kf4 *')
    find('#load-position [type=submit]').click()
    expect(find('#moves button')).to_have_count(2)
    expect(find('#moves span').first).to_have_text('80...')
    expect(find('#moves button').first).to_have_text('b1=Q')
    find('#position').click()
    find('#fen').fill('7k/4P3/8/8/8/8/8/K7 w - - 0 1')
    find('#load-position [type=submit]').click()
    expect(sq('e7').locator('svg')).to_have_count(1)
    sq('e7').click()
    sq('e8').click()
    expect(find('#promotions button')).to_have_count(4)
    find('[data-promo="r"]').click()
    expect(find('#moves button')).to_have_text('e8=R+')
    # The embedded four-piece solver proves a mate. The lightweight pawn
    # solver only knows the outcome and distance to the next reset.
    find('#time').select_option('1000')
    find('#position').click()
    find('#fen').fill('8/3P4/7k/8/8/2R5/8/K7 w - - 99 1')
    find('#load-position [type=submit]').click()
    expect(find('#advantage')).to_have_text('White wins')
    expected = '1–0' if lite else 'M4'
    expect(find('#eval')).to_have_text(expected)
    expect(find('#detail')).to_contain_text('Tablebase')
    expect(find('#stats')).to_contain_text('Tablebase')
    expect(find('.score').first).to_have_text(expected)
    if not lite:
        find('#preview').click()
        expect(find('#at-ply')).to_contain_text('1/7 · d8=Q')
        expect(sq('d8')).to_have_attribute('aria-label', 'd8, White queen')
        for _ in range(6):
            find('#pv-next').click()
        expect(find('#at-ply')).to_contain_text('#')
        expect(find('#pv-next')).to_be_disabled()
        page.keyboard.press('Escape')
    # The diagram alone is a loss. With its PGN history, Black can claim
    # a draw with Kh4 even though the ordinary longest defense is Kf4.
    find('#position').click()
    find('#pgn-tab').click()
    find('#pgn').fill('[SetUp "1"]\n[FEN "8/6Q1/8/8/7k/8/8/5K2 w - - 60 1"]\n'
                      '1. Qh7+ Kg4 2. Qg7+ Kh4 3. Qh7+ Kg4 4. Qg7+ *')
    find('#load-position [type=submit]').click()
    expect(find('#eval')).to_have_text('½–½')
    expect(find('.pv b').first).to_have_text('Kh4')
    expect(find('#advantage')).to_have_text('Draw')
    find('#position').click()
    expect(find('#fen')).to_have_value('8/6Q1/8/8/6k1/8/8/5K2 b - - 67 4')
    find('#load-position [type=submit]').click()
    expect(find('#eval')).to_have_text('M7')
    expect(find('.pv b').first).to_have_text('Kf4')
    if five:
        find('#position').click()
        find('#fen').fill('6R1/5P1k/4K3/8/8/8/5r2/8 w - - 99 1')
        find('#load-position [type=submit]').click()
        expect(find('.pv b')).to_have_text(['f8=R', 'f8=Q', 'f8=B', 'f8=N+'])
        expect(find('.score')).to_have_text(['1–0', '½–½', '½–½', '½–½'])
        expect(find('#stats')).to_contain_text('Tablebase')
        find('#preview').click()
        expect(sq('f8')).to_have_attribute('aria-label', 'f8, White rook')
        expect(find('#pv-next')).to_be_disabled()
        page.keyboard.press('Escape')
    find('#position').click()
    find('#fen').fill('7k/6Q1/6K1/8/8/8/8/8 b - - 0 1')
    find('#load-position [type=submit]').click()
    expect(find('#candidates')).to_contain_text('White wins')
    find('#again').click()
    find('#colors label').last.click()
    expect(find('#new-level')).to_have_value('3200')
    find('#start-game .toggle').click()
    expect(find('#new-elo')).to_have_text('2800')
    find('#new-level').press('Home')
    find('#start-game [type=submit]').click()
    expect(find('#moves button')).to_have_count(1)
    expect(find('#elo')).to_have_text('400')
    expect(find('#bottom')).to_contain_text('Black')
    page.set_viewport_size({'width': 390, 'height': 844})
    expect(candidates).to_have_count(4)
    if screenshots:
        page.screenshot(path=screenshots / 'mobile.png', full_page=True)
    # Start as Black and inspect an actual engine move, not the shorter
    # four-line preview shown on the player's turn.
    find('#new').click()
    find('#new-level').press('End')
    expect(find('#new-max')).to_be_checked()
    expect(find('#new-elo')).to_have_text('3200')
    expect(find('#new-level-info')).to_contain_text('unverified')
    with page.expect_response(lambda r: r.url.endswith('/api/position') and r.request.post_data_json.get('ms')) as reply:
        find('#start-game [type=submit]').click()
    data = reply.value.request.post_data_json
    assert data['elo'] is None and data['ms'] == 1000 and not data['analyse'], data
    assert not reply.value.json()['search']['choices']
    expect(find('#moves button')).to_have_count(1)
    expect(find('#status')).to_contain_text('Your turn')
    expect(find('#elo')).to_have_text('3200')
    for width, height in [(320, 640), (390, 844), (768, 1024), (980, 720), (1440, 900)]:
        page.set_viewport_size({'width': width, 'height': height})
        assert page.evaluate('document.body.scrollWidth <= innerWidth')
        rect = find('#board').bounding_box()
        assert abs(rect['width']-rect['height']) < 1, rect
    find('#settings .toggle').click()
    expect(level).to_have_value('400')
    expect(find('.pct')).to_have_count(4)
    assert not errors, errors
    page.close()


def studies(browser, url, lite):
    page = browser.new_page(viewport={'width': 390, 'height': 844})
    errors, searches = [], []
    page.on('pageerror', lambda e: errors.append(str(e)))
    page.on('request', lambda req: searches.append(req.url) if req.url.endswith('/api/analysis') else None)
    find = page.locator
    page.goto(url)
    find('#analyze').click()
    find('[data-square="e2"]').click()
    find('[data-square="e4"]').click()
    expect(find('#moves button')).to_have_text('e4')
    saved = page.evaluate('localStorage.getItem("parallax.game.1")')
    find('#position').click()
    find('#examples summary').click()
    searches.clear()
    find('#examples a[href="?example=promotion"]').click()
    expect(find('#board .piece')).to_have_count(4)
    expect(find('#study-choices button')).to_have_count(4)
    expect(find('#arrows path')).to_have_count(0)
    expect(find('#analysis-settings')).to_be_hidden()
    expect(find('#insight')).to_be_hidden()
    assert not searches, searches
    # The board and the shortcuts both play a real move. An ordinary king
    # move runs out the halfmove clock, even though it leaves the pawn on b7.
    for choice, answer in [('queen', 'b8=Q stalemates'), ('rook', 'b8=R stalemates'),
                           ('knight', 'b8=N+ draws'), (None, 'Kb8 draws')]:
        if choice:
            find('#study-choices button').filter(has_text=choice).click()
        else:
            find('[data-square="a8"]').click()
            find('[data-square="b8"]').click()
        expect(find('#study-prompt')).to_have_text(answer)
        expect(find('#eval')).to_have_text('½–½' if choice == 'knight' else 'Draw')
        find('#undo').click()
        expect(find('#study-choices')).to_be_visible()
    find('[data-square="b7"]').click()
    find('[data-square="b8"]').click()
    find('[data-promo="b"]').click()
    expect(find('#study-prompt')).to_have_text('b8=B wins!')
    find('#solution').click()
    expect(find('.pv b')).to_have_text(['b8=B', 'b8=Q', 'b8=R', 'b8=N+'])
    expect(find('#eval')).to_have_text('1–0' if lite else 'M31')
    find('#preview').click()
    if lite:
        expect(find('#pv-ply')).to_be_hidden()
    else:
        expect(find('#at-ply')).to_have_text('1/61 · b8=B')
        page.keyboard.press('End')
        expect(find('#at-ply')).to_have_text('61/61 · Bc3#')
        expect(find('#pv-next')).to_be_disabled()
        find('#pv-ply').focus()
        page.keyboard.press('Home')
        page.keyboard.press('ArrowRight')
        expect(find('#at-ply')).to_have_text('2/61 · Kb5')
    page.keyboard.press('Escape')
    expect(find('[data-square="b7"]')).to_have_attribute('aria-label', 'b7, White pawn')
    expect(find('#moves button')).to_have_text('b8=B')
    find('#reset-study').click()
    expect(find('#study-choices')).to_be_visible()
    expect(find('#moves button')).to_have_count(0)
    for width in (320, 390, 768, 980, 1440):
        page.set_viewport_size({'width': width, 'height': 900})
        assert page.evaluate('document.body.scrollWidth <= innerWidth')
    page.goto(url + '/?example=repetition')
    expect(find('#eval')).to_have_text('½–½')
    expect(find('.pv b').first).to_have_text('Kh4')
    expect(find('#moves button')).to_have_count(7)
    squares = find('.sq').evaluate_all('squares => squares.map(s => s.ariaLabel)')
    find('#compare').click()
    expect(find('#eval')).to_have_text('M7')
    expect(find('.pv b').first).to_have_text('Kf4')
    expect(find('#moves button')).to_have_count(0)
    assert squares == find('.sq').evaluate_all('squares => squares.map(s => s.ariaLabel)')
    find('#compare').click()
    expect(find('#eval')).to_have_text('½–½')
    page.goto(url + '/?example=evans')
    expect(find('#moves button')).to_have_count(16)
    expect(find('#moves button').last).to_have_text('Bb6')
    find('#play').click()
    expect(find('#kind')).to_have_text('Move forecast')
    expect(find('#elo')).to_have_text('1500')
    expect(find('.candidate')).to_have_count(4)
    find('#flip').click()
    assert page.evaluate('localStorage.getItem("parallax.game.1")') == saved
    find('#my-board').click()
    expect(find('#moves button')).to_have_text('e4')
    expect(find('#study')).to_be_hidden()
    assert not errors, errors
    page.close()


def bounds(browser, url):
    # Analysis usually requests four lines and the search only publishes
    # a bound for one line. Replay that wire format at a deterministic time.
    page = browser.new_page()
    def bound(route):
        black = bool(route.request.post_data_json['moves'])
        move, san = ('e7e5', 'e5') if black else ('e2e4', 'e4')
        line = dict(move=move, pv=[move], san=san, score=33, lowerBound=True)
        search = dict(best=move, lines=[line], depth=3, nodes=42, time=1, nps=42000)
        route.fulfill(content_type='application/x-ndjson', body=json.dumps({'search': search})+'\n')
    page.route('**/api/analysis', bound)
    page.goto(url)
    page.locator('#analyze').click()
    for value in ('≥+0.33', '≤−0.33'):
        expect(page.locator('#eval')).to_have_text(value)
        expect(page.locator('.score')).to_have_text(value)
        expect(page.locator('#advantage')).to_have_text('Score bound')
        if value.startswith('≥'):
            page.locator('[data-square="e2"]').click()
            page.locator('[data-square="e4"]').click()
    page.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--screenshots', type=Path)
    parser.add_argument('--browser', type=Path, help='existing Chromium/Chrome executable')
    parser.add_argument('--engine', type=Path, default=ROOT / 'parallax')
    variant = parser.add_mutually_exclusive_group()
    variant.add_argument('--lite', action='store_true', help='expect the FOUR=0 solver')
    variant.add_argument('--five', action='store_true', help='also check FIVE=1 underpromotions')
    args = parser.parse_args()
    if args.screenshots:
        args.screenshots.mkdir(exist_ok=True, parents=True)
    with server(args.engine) as url, sync_playwright() as manager:
        browser = manager.chromium.launch(executable_path=args.browser)
        try:
            test(browser, url, args.screenshots, args.lite, args.five)
            studies(browser, url, args.lite)
            bounds(browser, url)
        finally:
            browser.close()
    print('Browser: play, rating, reply subsets, streaming, bounds, tablebase results, preview, history, FEN, PGN, promotion, studies and layout passed')
