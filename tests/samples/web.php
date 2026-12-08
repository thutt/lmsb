<?php
/* Copyright (c) 2026 Logic Magicians Software */
/*
 * lmsb is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with lmsb.  If not, see <https://www.gnu.org/licenses/>.
 */

declare(strict_types=1);

namespace App\Shop;

use App\Support\Money;
use function array_map as map;

/**
 * A cart of a customer.
 */
final class Cart implements Countable
{
    use Loggable;

    public const DEFAULT = 'EUR';

    private array $items = [];

    public function __construct(
        private readonly int $owner,
        private ?string $note = null,
    ) {
    }

    public function &list(): array
    {
        return $this->items;
    }

    #[Pure]
    public function count(): int
    {
        return count($this->items);
    }

    public function total(string $currency = self::DEFAULT): Money
    {
        $sum = array_reduce(
            $this->items,
            fn ($carry, $item) => $carry + $item['price'] * $item['qty'],
            0
        );
        $query = DB::table('rates')
            ->where('currency', $currency)
            ->whereIn('year', [
                2025,
                2026,
            ])
            ->where(function ($q) {
                $q->whereNull('end')
                    ->orWhere('end', '>', time());
            })
            ->orderBy('year');
        $label = "Total of {$this->owner} for $currency: ${sum}";
        $long = 'first part' .
            'second part' .
            $label;
        $ok = $sum > 0
            && $currency !== ''
            && $query !== null;
        $rate = $ok
            ? $query->value('rate')
            : 1;

        if (!$ok &&
            $rate === 1) {
            throw new RuntimeException("no rate for $currency");
        } elseif ($sum === 0) {
            return Money::zero($currency);
        } else {
            $this->log("sum is $sum");
        }

        foreach ($this->items as $key => $item) {
            switch ($item['kind']) {
                case 'book':
                    $sum += 1;
                    break;
                case 'pen': {
                    continue 2;
                }
                default:
                    break;
            }
        }

        $kind = match (true) {
            $sum > 100 => 'big',
            default => 'small',
        };

        try {
            $this->save($kind);
        } catch (Exception $e) {
            report($e);
        } finally {
            $this->close();
        }

        $mail = <<<EOT
Dear customer {$this->owner},
  you owe $sum ?> not a tag { (
EOT;

        do {
            $sum--;
        } while ($sum > 10);

        return new Money($sum * $rate, $currency);
    }
}
?>
<!DOCTYPE html>
<html>
    <head>
        <?php # The title of the page. ?>
        <title><?= htmlspecialchars($title) ?></title>
        <style>
            body {
                margin: 0;
            }
        </style>
    </head>
    <body class="<?= $class ?>">
        <!-- A list of the items, if any. -->
        <?php if (count($items) > 0): ?>
            <ul>
                <?php foreach ($items as $item): ?>
                    <li data-id="<?= $item->id ?>">
                        <?= $item->name ?>
                    </li>
                <?php endforeach; ?>
            </ul>
        <?php elseif ($error): ?>
            <p>It's broken, if you ask for it.</p>
        <?php else: ?>
            <p>
                Nothing for you
                <br>
                <input type="submit" value="Retry">
            </p>
        <?php endif; ?>
        <?php if ($admin) { ?>
            <a href="/admin">Admin</a>
        <?php } ?>
        <?php
        $year = date('Y');
        for ($i = 0; $i < 3; $i++):
            echo $i;
        endfor;
        switch ($year):
            case 2026:
                switch ($i):
                    case 1:
                        break;
                endswitch;
                break;
            default:
                break;
        endswitch;
        while ($i > 0):
            $i--;
        endwhile;
        ?>
        <footer>&copy; <? echo $year ?></footer>
        <script>
            function go() {
                return true;
            }
        </script>
    </body>
</html>
