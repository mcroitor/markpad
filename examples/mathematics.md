# Fitting a line to data

Three readings from a sensor give the following measurements. We want a straight line that predicts the reading at a new time.

| Time x (s) | Reading y (cm) | Product xy |
| --- | --- | --- |
| 1 | 2 | 2 |
| 2 | 3 | 6 |
| 3 | 7 | 21 |

## Least squares

For the model $y = ax + b$, define the residual as the difference between a reading and its prediction. Choose the slope and intercept that minimize the sum of squared residuals:

$$
S(a,b) = \sum_{i=1}^{n} (y_i - ax_i - b)^2.
$$

The sample means are $\bar{x} = 2$ and $\bar{y} = 4$. Subtracting these means gives a convenient formula for the slope:

$$
a = \frac{\sum_{i=1}^{n} (x_i-\bar{x})(y_i-\bar{y})}
         {\sum_{i=1}^{n} (x_i-\bar{x})^2} = \frac{5}{2}.
$$

The fitted line passes through the point $(2,4)$, so the intercept is $b = 4 - 2a = -1$.

## Checking the result

The predicted readings are 1.5, 4 and 6.5 cm. The residuals add to zero, and their squared sum is 1.5.

> [!TIP]
> Predict the reading at 2.5 seconds. Then try 20 seconds. Which prediction would you trust more, and why?
