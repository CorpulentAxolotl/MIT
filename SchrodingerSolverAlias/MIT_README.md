I highly advise against running this yourself; the estimated compute time is ~20 minutes.

However, if you do want to run it, simply press 1 to start the linear algebra process. 

The result is a box-confined (boundaries are infinity) electron wavefunction with a positive charge in the center and a negative charge somewhere.
Once again, left hold to move camera, right hold to resample. Red colored particles are closer to the negative charge.

Math details: essentially the Laplacian and potential terms are turned into matrices, diagonal-sparse and diagonal, respectively.

Potential is diagonal because it is a fixed value for a point in space, multiplied by the value of that point. That should make enough sense.

The Laplacian matrix is assembled with rows that "sample" the wavefunction at different points, specifically the focus point and the points around it, 7 points in total. You can then use the SCD to get the effective 2nd derivative terms: [f(x+h)-2f(x)+f(x-h)]/h^2. In total, the contributions look like 1/h^2, 1/h^2, 1/h^2, -6/h^2, 1/h^2, 1/h^2, 1/h^2. Maybe this matrix is a 7-diagonal matrix, but honestly I haven't bothered to figure out what it looks like.

The wavefunction is represented by an N^3 vector with a value for each point in discrete space.
Since the equation is time-independent, the RHS of the TISE is a scalar times the wavefunction, which gives a perfect eigenvector/value problem, with the Hamiltonian as the matrix, and the energy of the base state as the eigenvalue. Plug this matrix into a LinAlg solver like C++ Spectra, and you get your wavefunction and energy; then just visualize this with what I did.

Created 11th grade spring
