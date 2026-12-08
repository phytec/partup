Contributing
============

Reporting Issues
----------------

We are happy for any reported issues about partup. You can report them at
`github.com/phytec/partup/issues <https://github.com/phytec/partup/issues>`_.
Make sure that you do not create duplicates by searching existing issues first.

Coding Style
------------

The C sources in ``src/`` and ``tests/`` follow the style described by the
`uncrustify <https://uncrustify.sourceforge.net/>`_ configuration file
``tools/format/uncrustify.cfg``. Format your changes before submitting them:

.. code-block:: sh

   ./tools/format/format.sh fix

The continuous integration checks the same rules with
``./tools/format/format.sh check``, which lists the files that are not
formatted and fails. Both commands need uncrustify to be installed; the
configuration is verified with uncrustify 0.78.1 and 0.83.0.

Some of the rules the configuration enforces:

-  Four spaces for indentation, no tabs.
-  The return type of a function definition on its own line.
-  The opening brace of a statement on the same line, of a function
   definition on its own line.
-  ``case`` labels at the indentation level of ``switch``.
-  Spaces inside parentheses of conditions, for example ``if (foo)``.
