# Copyright (c) 2026 Logic Magicians Software
#
# lmsb is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free
# Software Foundation, either version 3 of the License, or (at your option)
# any later version.
#
# lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
# WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
# FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
# details.
#
# You should have received a copy of the GNU General Public License along
# with lmsb.  If not, see <https://www.gnu.org/licenses/>.

library(dplyr)
library(ggplot2)

threshold <- 10
pattern <- r"---(a "quoted" ) text)---"
other <- R"--[ ]" still }]--"

summarise_sales <- function(data, minimum = threshold,
                            verbose = FALSE) {
  if (!is.data.frame(data))
    stop("data must be a data frame")

  total <- data %>%
    filter(amount > minimum) %>%
    group_by(region) %>%
    summarise(
      sum = sum(amount),
      n = n(),
      .groups = "drop"
    ) %>%
    arrange(desc(sum))

  if (verbose) {
    message("rows: ", nrow(total))
  } else if (nrow(total) == 0)
    warning("no rows")
  else
    invisible(NULL)

  for (i in seq_len(nrow(total)))
    print(total[i, ])

  while (nrow(total) > 100)
    total <- total[-1, ]

  score <-
    total$sum /
    total$n
  flag <- any(score > 1) &&
    all(score < 100) ||
    FALSE

  result <- lapply(split(total, total$region), function(x) {
    x$sum
  })

  adder <- function(x, y)
    x + y

  repeat {
    if (flag) break
    flag <- TRUE
  }

  list(total = total, result = result)
}

plot_sales <- function(total) {
  ggplot(total, aes(x = region, y = sum)) +
    geom_col() +
    labs(
      title = "Sales",
      y = NULL
    ) +
    theme_minimal()
}

values <- c(1, 2,
            3)
squares <- values |>
  sapply(\(v) v^2) |>
  sum()
if (length(values) > 2) {
  print(squares)
}
