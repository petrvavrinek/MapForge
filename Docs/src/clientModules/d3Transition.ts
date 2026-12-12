/**
 * Registers selection.transition() on d3-selection.
 * Mermaid's flowchart tooltips call it on hover, but webpack drops the side-effect import because the d3 bundle is marked side-effect free.
 */
import 'd3-transition';
